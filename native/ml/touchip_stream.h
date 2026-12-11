#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

#include "physics/physics_engine.h"
#include "touchip_infer.h"

namespace sensemu {

struct MlStatus {
    bool loaded = false;
    bool active = false;
    uint64_t chunksGenerated = 0;
    uint64_t touchEventsSeen = 0;
    std::string lastError;
};

class TouchipStream {
public:
    static TouchipStream& instance();

    // Load embedded .tipw weights (zero-copy from .rodata via xmake bin2obj) and start worker
    bool init();
    bool isLoaded() const { return loaded_.load(std::memory_order_relaxed); }

    // Called from system_server PointerEventDispatcher hook (lock-light, non-blocking)
    // action: 0=DOWN, 1=UP, 2=MOVE, 3=CANCEL
    void onTouchEvent(int action, float nx, float ny, int64_t bootNs);

    // O(1) interpolated lookup for PhysicsEngine::stepLocked(nowNs).
    bool sample(int64_t nowNs, Preset preset, int deviceOrientation, Vec3& outAcc, Vec3& outGyro);

    MlStatus status() const;

private:
    TouchipStream() = default;
    ~TouchipStream();

    void workerLoop();
    void produceChunkLocked(int64_t startNs, int regimeId, bool forceReanchor);
    float nextGaussian();

    static constexpr int64_t kDtNs = 10'000'000LL; // 10ms @ 100Hz
    static constexpr int kChunk = touchip::TouchipEngine::kStreamSteps; // 32 (320ms)
    static constexpr int kRingSize = 128; // 1.28s ring buffer

    struct Frame {
        int64_t tNs = 0;
        float v[6] = {};
    };

    touchip::TouchipEngine engine_;

    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::thread worker_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> loaded_{false};
    std::atomic<uint64_t> chunksGenerated_{0};
    std::atomic<uint64_t> touchEventsSeen_{0};
    std::string lastError_;

    int64_t lastDemandNs_ = 0;
    int activeRegime_ = 0;

    Frame ring_[kRingSize];
    int64_t tailNs_ = 0;
    float prevImu_[kChunk * 6] = {};

    bool touching_ = false;
    int64_t lastTouchNs_ = 0;
    int64_t downNs_ = 0;
    int64_t upNs_ = 0;
    float touchNx_ = 0.5f;
    float touchNy_ = 0.5f;
    float touchVx_ = 0.0f;
    float touchVy_ = 0.0f;
    bool touchDirty_ = false;

    uint64_t rngState_ = 0x517cc1b727220a95ULL;
};

} // namespace sensemu
