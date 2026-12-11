#include "ml/touchip_stream.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sys/stat.h>

#include "common/log.h"

namespace sensemu {

namespace {

constexpr float kPi = 3.14159265358979323846f;

int presetToRegime(Preset preset, int deviceOrientation) {
    if (preset == Preset::HandheldWalk) return 1; // handheld_walk
    if (preset == Preset::DeskTouch) return 2;    // desk_touch
    if (deviceOrientation == 1 || deviceOrientation == 3) return 3; // landscape
    return 0; // handheld_browse
}

} // namespace

TouchipStream& TouchipStream::instance() {
    static TouchipStream inst;
    return inst;
}

TouchipStream::~TouchipStream() {
    stop_.store(true);
    cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

bool TouchipStream::init(const std::string& modelPath) {
    bool ok = reload(modelPath);
    std::lock_guard<std::mutex> lk(mu_);
    if (!worker_.joinable()) {
        stop_.store(false);
        worker_ = std::thread(&TouchipStream::workerLoop, this);
    }
    return ok;
}

bool TouchipStream::reload(const std::string& modelPath) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<std::string> candidates;
    if (!modelPath.empty()) {
        candidates.push_back(modelPath);
    } else {
        candidates.push_back(kSystemModelPath);
        candidates.push_back(kFallbackModelPath);
    }

    bool ok = false;
    std::string lastErr;
    for (const auto& cand : candidates) {
        std::string err;
        if (engine_.loadFromFile(cand, &err)) {
            modelPath_ = cand;
            ok = true;
            break;
        }
        lastErr = err;
    }

    loaded_.store(ok);
    if (ok) {
        lastError_.clear();
        tailNs_ = 0;
        std::memset(prevImu_, 0, sizeof(prevImu_));
        SEMU_LOGI("TouchipStream loaded model: %s", modelPath_.c_str());
    } else {
        lastError_ = lastErr;
        SEMU_LOGW("TouchipStream model not loaded: %s", lastErr.c_str());
    }
    cv_.notify_all();
    return ok;
}

bool TouchipStream::loadFromBytes(const uint8_t* data, size_t len, bool persistToDisk) {
    if (!data || len < 16) return false;
    std::lock_guard<std::mutex> lk(mu_);
    std::string err;
    bool ok = engine_.loadFromMemory(data, len, &err);
    loaded_.store(ok);
    if (!ok) {
        lastError_ = err;
        SEMU_LOGE("TouchipStream loadFromBytes failed: %s", err.c_str());
        return false;
    }
    lastError_.clear();
    tailNs_ = 0;
    std::memset(prevImu_, 0, sizeof(prevImu_));

    if (persistToDisk) {
        mkdir(kSystemModelDir, 0755);
        std::string tmpPath = std::string(kSystemModelPath) + ".tmp";
        std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
        if (ofs.is_open()) {
            ofs.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(len));
            ofs.close();
            if (ofs.good() && rename(tmpPath.c_str(), kSystemModelPath) == 0) {
                chmod(kSystemModelPath, 0644);
                modelPath_ = kSystemModelPath;
                SEMU_LOGI("TouchipStream persisted %zu bytes to %s", len, kSystemModelPath);
            } else {
                modelPath_ = "<memory>";
                SEMU_LOGW("TouchipStream loaded in memory; persist rename failed");
            }
        } else {
            modelPath_ = "<memory>";
            SEMU_LOGW("TouchipStream loaded in memory; cannot write %s", tmpPath.c_str());
        }
    } else {
        modelPath_ = "<memory>";
    }
    cv_.notify_all();
    return true;
}

void TouchipStream::onImpulse(int kind, float nx, float ny, float nx2, float ny2, int durationMs) {
    int64_t nowNs = PhysicsEngine::nowBoottimeNs();
    if (kind == 0) { // tap
        onTouchEvent(0, nx, ny, nowNs);
    } else if (kind == 1) { // swipe
        std::lock_guard<std::mutex> lk(mu_);
        float durSec = std::max(0.04f, static_cast<float>(durationMs) * 1e-3f);
        touching_ = true;
        downNs_ = nowNs;
        lastTouchNs_ = nowNs;
        touchNx_ = std::clamp(nx, 0.0f, 1.0f);
        touchNy_ = std::clamp(ny, 0.0f, 1.0f);
        touchVx_ = std::clamp((nx2 - nx) / durSec, -10.0f, 10.0f);
        touchVy_ = std::clamp((ny2 - ny) / durSec, -10.0f, 10.0f);
        touchDirty_ = true;
        touchEventsSeen_.fetch_add(1, std::memory_order_relaxed);
        cv_.notify_one();
    }
}

void TouchipStream::setEnabled(bool enabled) {
    enabled_.store(enabled);
    cv_.notify_all();
}

void TouchipStream::onTouchEvent(int action, float nx, float ny, int64_t bootNs) {
    if (bootNs <= 0) bootNs = PhysicsEngine::nowBoottimeNs();
    nx = std::clamp(nx, 0.0f, 1.0f);
    ny = std::clamp(ny, 0.0f, 1.0f);
    touchEventsSeen_.fetch_add(1, std::memory_order_relaxed);

    bool shouldWake = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        float dtSec = (lastTouchNs_ > 0 && bootNs > lastTouchNs_)
            ? static_cast<float>(bootNs - lastTouchNs_) * 1e-9f
            : 0.01f;

        if (action == 0) { // ACTION_DOWN
            touching_ = true;
            downNs_ = bootNs;
            touchNx_ = nx;
            touchNy_ = ny;
            touchVx_ = 0.0f;
            touchVy_ = 0.0f;
            touchDirty_ = true;
            shouldWake = true;
        } else if (action == 2) { // ACTION_MOVE
            if (dtSec > 0.002f && dtSec < 0.2f) {
                float vx = std::clamp((nx - touchNx_) / dtSec, -10.0f, 10.0f);
                float vy = std::clamp((ny - touchNy_) / dtSec, -10.0f, 10.0f);
                touchVx_ = 0.5f * touchVx_ + 0.5f * vx;
                touchVy_ = 0.5f * touchVy_ + 0.5f * vy;
            }
            touchNx_ = nx;
            touchNy_ = ny;
            touching_ = true;
            // Re-trigger mid-swipe if moving fast and not already dirty
            if (std::hypot(touchVx_, touchVy_) > 1.2f && !touchDirty_) {
                touchDirty_ = true;
                shouldWake = true;
            }
        } else if (action == 1 || action == 3) { // ACTION_UP / ACTION_CANCEL
            touching_ = false;
            upNs_ = bootNs;
            touchNx_ = nx;
            touchNy_ = ny;
            touchVx_ = 0.0f;
            touchVy_ = 0.0f;
            touchDirty_ = true;
            shouldWake = true;
        }
        lastTouchNs_ = bootNs;
    }
    if (shouldWake) {
        cv_.notify_one();
    }
}

bool TouchipStream::sample(
    int64_t nowNs, Preset preset, int deviceOrientation, Vec3& outAcc, Vec3& outGyro
) {
    if (!enabled_.load(std::memory_order_relaxed) || !loaded_.load(std::memory_order_relaxed)) {
        return false;
    }
    if (preset == Preset::Passthrough || preset == Preset::Shake) {
        return false;
    }

    int reg = presetToRegime(preset, deviceOrientation);
    bool needWake = false;

    std::lock_guard<std::mutex> lk(mu_);
    lastDemandNs_ = nowNs;
    if (reg != activeRegime_) {
        activeRegime_ = reg;
        touchDirty_ = true;
        needWake = true;
    }

    if (tailNs_ == 0 || (tailNs_ - nowNs) < 160'000'000LL) {
        needWake = true;
    }
    if (needWake) {
        cv_.notify_one();
    }

    if (tailNs_ == 0 || nowNs > tailNs_ + 150'000'000LL) {
        return false;
    }

    // Clamp query into valid buffered range [tailNs_ - (kRingSize-2)*kDtNs, tailNs_]
    int64_t clampedNs = std::min(nowNs, tailNs_);
    int64_t tick0 = clampedNs / kDtNs;
    int64_t tick1 = tick0 + 1;
    float alpha = static_cast<float>(clampedNs - tick0 * kDtNs) / static_cast<float>(kDtNs);

    const Frame& f0 = ring_[static_cast<size_t>(tick0 % kRingSize)];
    const Frame& f1 = ring_[static_cast<size_t>(tick1 % kRingSize)];

    if (f0.tNs != tick0 * kDtNs) {
        return false;
    }
    const Frame& fb = (f1.tNs == tick1 * kDtNs) ? f1 : f0;
    float v[6];
    for (int c = 0; c < 6; ++c) {
        v[c] = f0.v[c] * (1.0f - alpha) + fb.v[c] * alpha;
    }
    outAcc = {v[0], v[1], v[2]};
    outGyro = {v[3], v[4], v[5]};
    return true;
}

float TouchipStream::nextGaussian() {
    auto nextU = [&]() -> float {
        uint64_t x = rngState_;
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        rngState_ = x;
        uint64_t v = x * 0x2545F4914F6CDD1DULL;
        return static_cast<float>((v >> 40) + 1) / static_cast<float>((1ULL << 24) + 2);
    };
    float u1 = nextU();
    float u2 = nextU();
    return std::clamp(std::sqrt(-2.0f * std::log(u1)) * std::cos(2.0f * kPi * u2), -2.5f, 2.5f);
}

void TouchipStream::produceChunkLocked(int64_t startNs, int regimeId, bool forceReanchor) {
    // Align startNs onto 10ms grid
    int64_t startTick = startNs / kDtNs;
    int64_t alignedStartNs = startTick * kDtNs;

    // Build history [32, 6] from ring buffer ending right before startTick
    if (forceReanchor && tailNs_ > 0) {
        for (int i = 0; i < kChunk; ++i) {
            int64_t tk = startTick - kChunk + i;
            const Frame& f = ring_[static_cast<size_t>(((tk % kRingSize) + kRingSize) % kRingSize)];
            if (f.tNs == tk * kDtNs) {
                std::memcpy(prevImu_ + i * 6, f.v, sizeof(float) * 6);
            } else {
                std::memset(prevImu_ + i * 6, 0, sizeof(float) * 6);
            }
        }
    }

    // Build upcoming 320ms touch conditioning sequence [32, 7]
    float touchSeq[kChunk * 7] = {};
    for (int i = 0; i < kChunk; ++i) {
        int64_t tNs = alignedStartNs + i * kDtNs;
        float* row = touchSeq + i * 7;
        bool isDownTick = (downNs_ > 0 && std::abs(tNs - downNs_) <= kDtNs);
        bool isUpTick = (upNs_ > 0 && std::abs(tNs - upNs_) <= kDtNs);
        // Project active touch forward smoothly for up to ~80ms during a gesture
        bool activeHere = touching_ && (tNs >= downNs_) && (tNs <= lastTouchNs_ + 80'000'000LL);
        if (isDownTick) row[1] = 1.0f;
        if (isUpTick) row[2] = 1.0f;
        if (activeHere || isDownTick) {
            row[0] = 1.0f;
            float dtPred = std::max(0.0f, static_cast<float>(tNs - lastTouchNs_) * 1e-9f);
            float px = std::clamp(touchNx_ + touchVx_ * dtPred, 0.0f, 1.0f);
            float py = std::clamp(touchNy_ + touchVy_ * dtPred, 0.0f, 1.0f);
            row[3] = px - 0.5f;
            row[4] = py - 0.5f;
            row[5] = touchVx_;
            row[6] = touchVy_;
        }
    }

    float regOh[4] = {};
    regOh[std::clamp(regimeId, 0, 3)] = 1.0f;

    float z[touchip::TouchipEngine::kStreamLatentDim];
    for (int i = 0; i < touchip::TouchipEngine::kStreamLatentDim; ++i) {
        z[i] = nextGaussian();
    }

    float prevCopy[kChunk * 6];
    std::memcpy(prevCopy, prevImu_, sizeof(prevCopy));

    // Unlock mutex while running ~2ms neural network forward pass so sensor thread never stalls!
    mu_.unlock();
    float outChunk[kChunk * 6] = {};
    bool ok = engine_.inferStreamImuRaw(prevCopy, touchSeq, regOh, z, outChunk);
    mu_.lock();

    if (!ok) return;

    for (int i = 0; i < kChunk; ++i) {
        int64_t tk = startTick + i;
        Frame& dst = ring_[static_cast<size_t>(((tk % kRingSize) + kRingSize) % kRingSize)];
        dst.tNs = tk * kDtNs;
        std::memcpy(dst.v, outChunk + i * 6, sizeof(float) * 6);
    }
    std::memcpy(prevImu_, outChunk, sizeof(prevImu_));
    tailNs_ = (startTick + kChunk - 1) * kDtNs;
    chunksGenerated_.fetch_add(1, std::memory_order_relaxed);
}

void TouchipStream::workerLoop() {
    while (!stop_.load()) {
        int64_t nowNs = PhysicsEngine::nowBoottimeNs();
        bool shouldRun = false;
        int64_t chunkStartNs = 0;
        int reg = 0;
        bool reanchor = false;

        {
            std::unique_lock<std::mutex> lk(mu_);
            cv_.wait_for(lk, std::chrono::milliseconds(40), [&]() {
                return stop_.load() || touchDirty_;
            });
            if (stop_.load()) break;

            bool active = enabled_.load() && loaded_.load() &&
                          (lastDemandNs_ > 0) && ((nowNs - lastDemandNs_) < 2'000'000'000LL);
            if (!active) {
                continue;
            }

            reg = activeRegime_;
            if (touchDirty_) {
                touchDirty_ = false;
                // Re-roll starting from right now so touch impact hits within <10ms with C0 seam!
                chunkStartNs = nowNs;
                reanchor = true;
                shouldRun = true;
            } else if (tailNs_ == 0 || nowNs > tailNs_ + 500'000'000LL) {
                std::memset(prevImu_, 0, sizeof(prevImu_));
                chunkStartNs = nowNs;
                reanchor = false;
                shouldRun = true;
            } else if ((tailNs_ - nowNs) < 220'000'000LL) {
                chunkStartNs = tailNs_ + kDtNs;
                reanchor = false;
                shouldRun = true;
            }

            if (shouldRun) {
                produceChunkLocked(chunkStartNs, reg, reanchor);
            }
        }
    }
}

MlStatus TouchipStream::status() const {
    std::lock_guard<std::mutex> lk(mu_);
    MlStatus st;
    st.enabled = enabled_.load(std::memory_order_relaxed);
    st.loaded = loaded_.load(std::memory_order_relaxed);
    int64_t nowNs = PhysicsEngine::nowBoottimeNs();
    st.active = st.enabled && st.loaded && (tailNs_ > 0) && (nowNs <= tailNs_ + 200'000'000LL);
    st.chunksGenerated = chunksGenerated_.load(std::memory_order_relaxed);
    st.touchEventsSeen = touchEventsSeen_.load(std::memory_order_relaxed);
    st.modelPath = modelPath_;
    st.lastError = lastError_;
    return st;
}

} // namespace sensemu
