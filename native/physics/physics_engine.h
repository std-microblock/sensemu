#pragma once

#include <android/sensor.h>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace sensemu {

enum class Preset : int {
    Passthrough = 0,
    HandheldBrowse = 1,
    HandheldWalk = 2,
    DeskTouch = 3,
    Shake = 4,
};

enum class StepMode : int {
    Passthrough = 0,
    Override = 1,
};

enum class DirectChannelPolicy : int {
    Monitor = 0,
    Block = 1,
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Quat {
    float w = 1.0f;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct PoseConfig {
    float pitchDeg = 48.0f;
    float rollDeg = -3.0f;
    float yawDeg = 18.0f;
    float lux = 240.0f;
    float proximity = 5.0f;
    float pressure = 1013.25f;
    int deviceOrientation = 0; // 0=portrait, 1=landscape-left, 3=landscape-right
};

struct ImpulseEvent {
    int kind = 0; // 0=tap, 1=swipe, 2=shake
    int64_t startNs = 0;
    int64_t durationNs = 0;
    float nx = 0.5f;
    float ny = 0.5f;
    float nx2 = 0.5f;
    float ny2 = 0.5f;
    float intensity = 1.0f;
};

struct SensorOverride {
    int32_t type = 0;
    float values[6] = {};
    int count = 0;
    int64_t expiresAtNs = 0; // 0 = indefinite
};

struct PhysicsSnapshot {
    int64_t timestampNs = 0;
    Preset preset = Preset::Passthrough;
    StepMode stepMode = StepMode::Passthrough;
    DirectChannelPolicy directChannelPolicy = DirectChannelPolicy::Monitor;
    float noiseScale = 1.0f;
    Quat q;
    Vec3 gyro;
    Vec3 gravity;
    Vec3 linearAcc;
    Vec3 acc;
    Vec3 mag;
    Vec3 orientationDeg; // azimuth, pitch, roll
    float lux = 240.0f;
    float proximity = 5.0f;
    float pressure = 1013.25f;
    int deviceOrientation = 0;
    uint64_t stepCount = 0;
};

class PhysicsEngine {
public:
    static PhysicsEngine& instance();

    void setPreset(Preset preset);
    Preset getPreset() const;
    bool isActive() const;

    void setPose(const PoseConfig& pose);
    PoseConfig getPose() const;

    void setStepMode(StepMode mode);
    StepMode getStepMode() const;

    void setDirectChannelPolicy(DirectChannelPolicy policy);
    DirectChannelPolicy getDirectChannelPolicy() const;

    void setNoiseScale(float scale);
    float getNoiseScale() const;

    void addImpulse(int kind, float nx, float ny, float nx2, float ny2, float intensity, int durationMs);
    void triggerShake(int durationMs, float intensity);
    void notifyExternalStep();

    void setOverride(int32_t sensorType, const float* values, int count, int durationMs);
    void clearOverride(int32_t sensorType);
    void clearAllOverrides();

    // Advance internal physics state up to `nowNs` (CLOCK_BOOTTIME).
    void stepTo(int64_t nowNs);

    // Fill an ASensorEvent for `ev.type` at `nowNs`.
    // Returns true if the event was rewritten, false if it should be passed through untouched.
    bool synthesizeEvent(ASensorEvent& ev, int64_t nowNs, float resolution = 0.0f);

    // Consume pending synthetic step detector tick (only when stepMode == Override).
    bool consumePendingStep(uint64_t& outStepCount);

    PhysicsSnapshot snapshot(int64_t nowNs);

    static int64_t nowBoottimeNs();
    static const char* presetName(Preset p);
    static bool parsePreset(const std::string& name, Preset& out);

private:
    PhysicsEngine();

    float nextGaussian();
    static float quantize(float v, float resolution);
    static Quat eulerToQuat(float pitchRad, float rollRad, float yawRad);
    static Vec3 rotateInverse(const Quat& q, const Vec3& vWorld);
    static Vec3 quatToAndroidOrientationDeg(const Quat& q);
    static Quat normalizeQuat(const Quat& q);

    void stepLocked(int64_t nowNs);

    mutable std::mutex mu_;

    Preset preset_ = Preset::Passthrough;
    Preset returnPreset_ = Preset::HandheldBrowse;
    int64_t shakeEndNs_ = 0;
    float shakeIntensity_ = 1.0f;

    StepMode stepMode_ = StepMode::Passthrough;
    DirectChannelPolicy directPolicy_ = DirectChannelPolicy::Monitor;
    float noiseScale_ = 1.0f;
    PoseConfig pose_;

    // Rigid body state
    int64_t lastStepNs_ = 0;
    int64_t originNs_ = 0;
    Quat q_;
    Quat qGame_;
    Vec3 omega_;       // rad/s in body frame
    Vec3 linearAcc_;   // m/s^2 in body frame
    Vec3 gravity_;     // m/s^2 in body frame
    Vec3 mag_;         // uT in body frame

    // OU stochastic wander state (micro-tremor & breathing)
    Vec3 ouAng_;       // rad
    Vec3 ouAcc_;       // m/s^2
    float ouLux_ = 0.0f;
    float ouPressure_ = 0.0f;
    float walkPhase_ = 0.0f;
    float extStepPulse_ = 0.0f;

    // Realistic fixed per-boot MEMS biases for uncalibrated sensors
    Vec3 biasAcc_{0.042f, -0.031f, 0.058f};
    Vec3 biasGyro_{0.0021f, -0.0017f, 0.0014f};
    Vec3 biasMag_{14.2f, -21.8f, 9.6f};

    // World geomagnetic field vector (typical East Asia ~50.4 uT)
    Vec3 worldMag_{0.0f, 34.5f, -36.8f};

    uint64_t stepCount_ = 2140;
    bool pendingStepTick_ = false;

    static constexpr int kMaxImpulses = 8;
    ImpulseEvent impulses_[kMaxImpulses];
    int impulseCount_ = 0;

    static constexpr int kMaxOverrides = 16;
    SensorOverride overrides_[kMaxOverrides];
    int overrideCount_ = 0;

    // Fast deterministic-quality xorshift64* PRNG (no allocations)
    uint64_t rngState_ = 0x9e3779b97f4a7c15ULL;
};

} // namespace sensemu
