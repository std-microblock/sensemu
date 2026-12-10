#include "physics/physics_engine.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <time.h>

namespace sensemu {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDeg2Rad = kPi / 180.0f;
constexpr float kRad2Deg = 180.0f / kPi;
constexpr float kGravity = 9.80665f;

// Standard Android Sensor.TYPE_* constants (stable across all Android versions)
constexpr int32_t kTypeAccelerometer = 1;
constexpr int32_t kTypeMagneticField = 2;
constexpr int32_t kTypeOrientation = 3;
constexpr int32_t kTypeGyroscope = 4;
constexpr int32_t kTypeLight = 5;
constexpr int32_t kTypePressure = 6;
constexpr int32_t kTypeProximity = 8;
constexpr int32_t kTypeGravity = 9;
constexpr int32_t kTypeLinearAcceleration = 10;
constexpr int32_t kTypeRotationVector = 11;
constexpr int32_t kTypeRelativeHumidity = 12;
constexpr int32_t kTypeAmbientTemperature = 13;
constexpr int32_t kTypeMagneticFieldUncalibrated = 14;
constexpr int32_t kTypeGameRotationVector = 15;
constexpr int32_t kTypeGyroscopeUncalibrated = 16;
constexpr int32_t kTypeSignificantMotion = 17;
constexpr int32_t kTypeStepDetector = 18;
constexpr int32_t kTypeStepCounter = 19;
constexpr int32_t kTypeGeomagneticRotationVector = 20;
constexpr int32_t kTypeTiltDetector = 22;
constexpr int32_t kTypeDeviceOrientation = 27;
constexpr int32_t kTypeStationaryDetect = 29;
constexpr int32_t kTypeMotionDetect = 30;
constexpr int32_t kTypeAccelerometerUncalibrated = 35;

constexpr int8_t kAccuracyHigh = 3;

Quat quatMul(const Quat& a, const Quat& b) {
    return {
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
    };
}

Quat quatConj(const Quat& q) {
    return {q.w, -q.x, -q.y, -q.z};
}

} // namespace

PhysicsEngine& PhysicsEngine::instance() {
    static PhysicsEngine inst;
    return inst;
}

PhysicsEngine::PhysicsEngine() {
    originNs_ = nowBoottimeNs();
    lastStepNs_ = originNs_;
    rngState_ ^= static_cast<uint64_t>(originNs_);
    if (rngState_ == 0) rngState_ = 0x123456789abcdefULL;

    q_ = eulerToQuat(pose_.pitchDeg * kDeg2Rad, pose_.rollDeg * kDeg2Rad, pose_.yawDeg * kDeg2Rad);
    qGame_ = eulerToQuat(pose_.pitchDeg * kDeg2Rad, pose_.rollDeg * kDeg2Rad, 0.0f);
    gravity_ = rotateInverse(q_, {0.0f, 0.0f, kGravity});
    mag_ = rotateInverse(q_, worldMag_);
}

int64_t PhysicsEngine::nowBoottimeNs() {
    struct timespec ts {};
    if (clock_gettime(CLOCK_BOOTTIME, &ts) != 0) return 0;
    return static_cast<int64_t>(ts.tv_sec) * 1000000000LL + static_cast<int64_t>(ts.tv_nsec);
}

const char* PhysicsEngine::presetName(Preset p) {
    switch (p) {
        case Preset::Passthrough: return "passthrough";
        case Preset::HandheldBrowse: return "handheld_browse";
        case Preset::HandheldWalk: return "handheld_walk";
        case Preset::DeskTouch: return "desk_touch";
        case Preset::Shake: return "shake";
    }
    return "passthrough";
}

bool PhysicsEngine::parsePreset(const std::string& name, Preset& out) {
    if (name == "passthrough" || name == "off" || name == "disabled") {
        out = Preset::Passthrough;
        return true;
    }
    if (name == "handheld_browse" || name == "handheld" || name == "browse") {
        out = Preset::HandheldBrowse;
        return true;
    }
    if (name == "handheld_walk" || name == "walk") {
        out = Preset::HandheldWalk;
        return true;
    }
    if (name == "desk_touch" || name == "desk") {
        out = Preset::DeskTouch;
        return true;
    }
    if (name == "shake") {
        out = Preset::Shake;
        return true;
    }
    return false;
}

void PhysicsEngine::setPreset(Preset preset) {
    std::lock_guard<std::mutex> lk(mu_);
    int64_t now = nowBoottimeNs();
    if (preset == Preset::Shake) {
        if (preset_ != Preset::Shake && preset_ != Preset::Passthrough) {
            returnPreset_ = preset_;
        } else if (preset_ == Preset::Passthrough) {
            returnPreset_ = Preset::HandheldBrowse;
        }
        shakeEndNs_ = now + 1200LL * 1000000LL;
        shakeIntensity_ = 1.0f;
    } else {
        shakeEndNs_ = 0;
        if (preset != Preset::Passthrough) {
            returnPreset_ = preset;
        }
        // Adjust default pitch naturally when switching between desk and handheld
        if (preset == Preset::DeskTouch) {
            pose_.pitchDeg = 0.6f;
            pose_.rollDeg = -0.4f;
        } else if (preset == Preset::HandheldBrowse && pose_.pitchDeg < 10.0f) {
            pose_.pitchDeg = 48.0f;
            pose_.rollDeg = -3.0f;
        } else if (preset == Preset::HandheldWalk && pose_.pitchDeg < 10.0f) {
            pose_.pitchDeg = 42.0f;
            pose_.rollDeg = -2.0f;
        }
    }
    preset_ = preset;
    stepLocked(now);
}

Preset PhysicsEngine::getPreset() const {
    std::lock_guard<std::mutex> lk(mu_);
    return preset_;
}

bool PhysicsEngine::isActive() const {
    std::lock_guard<std::mutex> lk(mu_);
    return preset_ != Preset::Passthrough;
}

void PhysicsEngine::setPose(const PoseConfig& pose) {
    std::lock_guard<std::mutex> lk(mu_);
    pose_ = pose;
    stepLocked(nowBoottimeNs());
}

PoseConfig PhysicsEngine::getPose() const {
    std::lock_guard<std::mutex> lk(mu_);
    return pose_;
}

void PhysicsEngine::setStepMode(StepMode mode) {
    std::lock_guard<std::mutex> lk(mu_);
    stepMode_ = mode;
}

StepMode PhysicsEngine::getStepMode() const {
    std::lock_guard<std::mutex> lk(mu_);
    return stepMode_;
}

void PhysicsEngine::setDirectChannelPolicy(DirectChannelPolicy policy) {
    std::lock_guard<std::mutex> lk(mu_);
    directPolicy_ = policy;
}

DirectChannelPolicy PhysicsEngine::getDirectChannelPolicy() const {
    std::lock_guard<std::mutex> lk(mu_);
    return directPolicy_;
}

void PhysicsEngine::setNoiseScale(float scale) {
    std::lock_guard<std::mutex> lk(mu_);
    noiseScale_ = std::clamp(scale, 0.0f, 5.0f);
}

float PhysicsEngine::getNoiseScale() const {
    std::lock_guard<std::mutex> lk(mu_);
    return noiseScale_;
}

void PhysicsEngine::addImpulse(int kind, float nx, float ny, float nx2, float ny2, float intensity, int durationMs) {
    std::lock_guard<std::mutex> lk(mu_);
    int64_t now = nowBoottimeNs();
    int dur = std::clamp(durationMs, 15, 3000);
    ImpulseEvent ev;
    ev.kind = kind;
    ev.startNs = now;
    ev.durationNs = static_cast<int64_t>(dur) * 1000000LL;
    ev.nx = std::clamp(nx, 0.0f, 1.0f);
    ev.ny = std::clamp(ny, 0.0f, 1.0f);
    ev.nx2 = std::clamp(nx2, 0.0f, 1.0f);
    ev.ny2 = std::clamp(ny2, 0.0f, 1.0f);
    ev.intensity = std::clamp(intensity, 0.1f, 3.0f);

    if (impulseCount_ < kMaxImpulses) {
        impulses_[impulseCount_++] = ev;
    } else {
        // Evict oldest
        for (int i = 1; i < kMaxImpulses; ++i) impulses_[i - 1] = impulses_[i];
        impulses_[kMaxImpulses - 1] = ev;
    }
}

void PhysicsEngine::triggerShake(int durationMs, float intensity) {
    std::lock_guard<std::mutex> lk(mu_);
    int64_t now = nowBoottimeNs();
    if (preset_ != Preset::Shake && preset_ != Preset::Passthrough) {
        returnPreset_ = preset_;
    } else if (preset_ == Preset::Passthrough) {
        returnPreset_ = Preset::HandheldBrowse;
    }
    int dur = std::clamp(durationMs, 200, 5000);
    shakeEndNs_ = now + static_cast<int64_t>(dur) * 1000000LL;
    shakeIntensity_ = std::clamp(intensity, 0.2f, 3.0f);
    preset_ = Preset::Shake;
}

void PhysicsEngine::notifyExternalStep() {
    std::lock_guard<std::mutex> lk(mu_);
    // When an external step provider increments steps while we are in handheld mode,
    // add a subtle correlated gait impulse so IMU stays physically coherent with external steps.
    extStepPulse_ = 1.0f;
}

void PhysicsEngine::setOverride(int32_t sensorType, const float* values, int count, int durationMs) {
    std::lock_guard<std::mutex> lk(mu_);
    int n = std::clamp(count, 0, 6);
    int64_t expNs = durationMs > 0 ? nowBoottimeNs() + static_cast<int64_t>(durationMs) * 1000000LL : 0;
    for (int i = 0; i < overrideCount_; ++i) {
        if (overrides_[i].type == sensorType) {
            for (int k = 0; k < n; ++k) overrides_[i].values[k] = values[k];
            overrides_[i].count = n;
            overrides_[i].expiresAtNs = expNs;
            return;
        }
    }
    if (overrideCount_ < kMaxOverrides) {
        auto& o = overrides_[overrideCount_++];
        o.type = sensorType;
        for (int k = 0; k < n; ++k) o.values[k] = values[k];
        o.count = n;
        o.expiresAtNs = expNs;
    }
}

void PhysicsEngine::clearOverride(int32_t sensorType) {
    std::lock_guard<std::mutex> lk(mu_);
    for (int i = 0; i < overrideCount_; ++i) {
        if (overrides_[i].type == sensorType) {
            overrides_[i] = overrides_[--overrideCount_];
            return;
        }
    }
}

void PhysicsEngine::clearAllOverrides() {
    std::lock_guard<std::mutex> lk(mu_);
    overrideCount_ = 0;
}

float PhysicsEngine::nextGaussian() {
    // Box-Muller using fast xorshift64*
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
    return std::sqrt(-2.0f * std::log(u1)) * std::cos(2.0f * kPi * u2);
}

float PhysicsEngine::quantize(float v, float resolution) {
    if (resolution <= 1e-7f) return v;
    return std::round(v / resolution) * resolution;
}

Quat PhysicsEngine::normalizeQuat(const Quat& q) {
    float n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    if (n < 1e-7f) return {1.0f, 0.0f, 0.0f, 0.0f};
    float inv = 1.0f / n;
    Quat out{q.w * inv, q.x * inv, q.y * inv, q.z * inv};
    if (out.w < 0.0f) {
        out.w = -out.w;
        out.x = -out.x;
        out.y = -out.y;
        out.z = -out.z;
    }
    return out;
}

Quat PhysicsEngine::eulerToQuat(float pitchRad, float rollRad, float yawRad) {
    // Intrinsic Z (yaw) -> X (pitch) -> Y (roll) matching Android device axes
    float cz = std::cos(yawRad * 0.5f), sz = std::sin(yawRad * 0.5f);
    float cx = std::cos(pitchRad * 0.5f), sx = std::sin(pitchRad * 0.5f);
    float cy = std::cos(rollRad * 0.5f), sy = std::sin(rollRad * 0.5f);

    Quat qz{cz, 0.0f, 0.0f, sz};
    Quat qx{cx, sx, 0.0f, 0.0f};
    Quat qy{cy, 0.0f, sy, 0.0f};
    return normalizeQuat(quatMul(quatMul(qz, qx), qy));
}

Vec3 PhysicsEngine::rotateInverse(const Quat& q, const Vec3& v) {
    // v_body = q^-1 * (0, v) * q
    Quat qv{0.0f, v.x, v.y, v.z};
    Quat r = quatMul(quatMul(quatConj(q), qv), q);
    return {r.x, r.y, r.z};
}

Vec3 PhysicsEngine::quatToAndroidOrientationDeg(const Quat& q) {
    // Rotation matrix from body to world: R
    float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
    float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
    float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;

    float r01 = 2.0f * (xy - wz);
    float r11 = 1.0f - 2.0f * (xx + zz);
    float r20 = 2.0f * (xz - wy);
    float r21 = 2.0f * (yz + wx);
    float r22 = 1.0f - 2.0f * (xx + yy);

    float azimuth = std::atan2(r01, r11) * kRad2Deg;
    if (azimuth < 0.0f) azimuth += 360.0f;
    float pitch = std::asin(std::clamp(-r21, -1.0f, 1.0f)) * kRad2Deg;
    float roll = std::atan2(-r20, r22) * kRad2Deg;
    return {azimuth, pitch, roll};
}

void PhysicsEngine::stepTo(int64_t nowNs) {
    std::lock_guard<std::mutex> lk(mu_);
    stepLocked(nowNs);
}

void PhysicsEngine::stepLocked(int64_t nowNs) {
    if (nowNs <= 0) nowNs = nowBoottimeNs();
    if (lastStepNs_ <= 0) lastStepNs_ = nowNs;

    // Auto-expire temporary Shake preset
    if (preset_ == Preset::Shake && shakeEndNs_ > 0 && nowNs >= shakeEndNs_) {
        preset_ = returnPreset_;
        shakeEndNs_ = 0;
    }

    int64_t dtNs = nowNs - lastStepNs_;
    if (dtNs < 500000LL) { // < 0.5 ms: avoid redundant sub-ms integration
        return;
    }
    // Cap dt to 100ms per integration step to prevent blow-up after long idle
    float dt = std::min(static_cast<float>(dtNs) * 1e-9f, 0.1f);
    lastStepNs_ = nowNs;

    float t = static_cast<float>(nowNs - originNs_) * 1e-9f;
    float ns = noiseScale_;

    // 1. Update Ornstein-Uhlenbeck stochastic wander (non-periodic human micro-tremor)
    float sqrtDt = std::sqrt(dt);
    float angSigma = 0.018f * ns;
    float accSigma = 0.06f * ns;
    if (preset_ == Preset::DeskTouch) {
        angSigma = 0.0008f * ns;
        accSigma = 0.005f * ns;
    } else if (preset_ == Preset::HandheldWalk) {
        angSigma = 0.045f * ns;
        accSigma = 0.22f * ns;
    }
    auto ouStep = [&](float& x, float tau, float sigma) {
        float decay = std::exp(-dt / tau);
        x = x * decay + sigma * std::sqrt(std::max(0.0f, 1.0f - decay * decay)) * nextGaussian();
    };
    ouStep(ouAng_.x, 1.4f, angSigma);
    ouStep(ouAng_.y, 1.7f, angSigma);
    ouStep(ouAng_.z, 2.3f, angSigma * 1.4f);
    ouStep(ouAcc_.x, 0.35f, accSigma);
    ouStep(ouAcc_.y, 0.35f, accSigma);
    ouStep(ouAcc_.z, 0.30f, accSigma);
    ouStep(ouLux_, 8.0f, 10.0f * ns);
    ouStep(ouPressure_, 20.0f, 0.04f * ns);

    // 2. Compute target orientation (breathing + slow posture drift + gait)
    float targetPitch = pose_.pitchDeg * kDeg2Rad;
    float targetRoll = pose_.rollDeg * kDeg2Rad;
    float targetYaw = pose_.yawDeg * kDeg2Rad;

    Vec3 gaitAcc{0.0f, 0.0f, 0.0f};
    Vec3 shakeOmega{0.0f, 0.0f, 0.0f};
    Vec3 shakeAcc{0.0f, 0.0f, 0.0f};

    if (preset_ == Preset::HandheldBrowse) {
        // Subtle breathing (~0.27 Hz) + natural wrist micro-sway (incommensurate freqs)
        targetPitch += 0.016f * std::sin(2.0f * kPi * 0.27f * t)
                     + 0.007f * std::sin(2.0f * kPi * 0.71f * t + 1.1f)
                     + ouAng_.x;
        targetRoll  += 0.014f * std::sin(2.0f * kPi * 0.19f * t + 0.5f)
                     + 0.006f * std::sin(2.0f * kPi * 0.63f * t + 2.3f)
                     + ouAng_.y;
        targetYaw   += 0.022f * std::sin(2.0f * kPi * 0.11f * t + 0.8f)
                     + ouAng_.z;
    } else if (preset_ == Preset::HandheldWalk) {
        // Walking cadence ~1.85 Hz (111 steps/min)
        float prevPhase = walkPhase_;
        float walkFreq = 1.85f;
        walkPhase_ += 2.0f * kPi * walkFreq * dt;
        if (walkPhase_ >= 2.0f * kPi) {
            walkPhase_ -= 2.0f * kPi;
            if (stepMode_ == StepMode::Override) {
                stepCount_ += 1;
                pendingStepTick_ = true;
            }
        }
        (void)prevPhase;
        targetPitch += 0.055f * std::sin(walkPhase_) + ouAng_.x;
        targetRoll  += 0.045f * std::sin(walkPhase_ * 0.5f + 0.4f) + ouAng_.y;
        targetYaw   += 0.035f * std::sin(walkPhase_ * 0.5f) + ouAng_.z;

        // Vertical bounce + lateral sway in body frame
        gaitAcc.y = 1.75f * std::sin(walkPhase_) + 0.45f * std::sin(2.0f * walkPhase_ + 0.6f);
        gaitAcc.z = 0.85f * std::cos(walkPhase_);
        gaitAcc.x = 0.55f * std::sin(walkPhase_ * 0.5f);
    } else if (preset_ == Preset::DeskTouch) {
        targetPitch += ouAng_.x;
        targetRoll  += ouAng_.y;
        targetYaw   += ouAng_.z;
    } else if (preset_ == Preset::Shake) {
        float f = 3.4f;
        float s = std::sin(2.0f * kPi * f * t);
        float c = std::cos(2.0f * kPi * f * t);
        float k = shakeIntensity_;
        targetRoll += 0.35f * k * s;
        targetPitch += 0.18f * k * c;
        shakeOmega.z = 4.2f * k * c;
        shakeOmega.y = 2.6f * k * s;
        shakeAcc.x = 14.5f * k * s;
        shakeAcc.y = 5.2f * k * c;
        shakeAcc.z = 3.8f * k * std::sin(2.0f * kPi * (f * 1.3f) * t);
    }

    // Correlated subtle gait bounce when external step counter increments
    if (extStepPulse_ > 0.01f) {
        gaitAcc.y += 0.9f * extStepPulse_;
        gaitAcc.z += 0.4f * extStepPulse_;
        extStepPulse_ *= std::exp(-dt / 0.16f);
    }

    // 3. Evaluate active touch / swipe impulses
    Vec3 impOmega{0.0f, 0.0f, 0.0f};
    Vec3 impAcc{0.0f, 0.0f, 0.0f};
    int alive = 0;
    for (int i = 0; i < impulseCount_; ++i) {
        const auto& imp = impulses_[i];
        int64_t ageNs = nowNs - imp.startNs;
        if (ageNs < 0 || ageNs > imp.durationNs + 80000000LL) {
            continue;
        }
        impulses_[alive++] = imp;
        float ageSec = static_cast<float>(ageNs) * 1e-9f;
        float durSec = std::max(0.02f, static_cast<float>(imp.durationNs) * 1e-9f);

        if (imp.kind == 0) {
            // Tap: damped impact pulse along -Z + lever-arm pitch/roll torque
            float env = std::exp(-ageSec / 0.032f) * std::sin(2.0f * kPi * 14.0f * ageSec);
            float armX = (imp.nx - 0.5f) * 2.0f; // [-1, +1] left..right
            float armY = (0.5f - imp.ny) * 2.0f; // [-1, +1] bottom..top
            impAcc.z -= 0.48f * imp.intensity * env;
            impAcc.x += 0.08f * imp.intensity * armX * env;
            impAcc.y += 0.08f * imp.intensity * armY * env;
            impOmega.x -= 0.11f * imp.intensity * armY * env;
            impOmega.y += 0.09f * imp.intensity * armX * env;
        } else if (imp.kind == 1) {
            // Swipe: smooth thumb drag torque across duration
            if (ageSec <= durSec) {
                float u = ageSec / durSec;
                float bell = std::sin(kPi * u);
                float dx = imp.nx2 - imp.nx;
                float dy = imp.ny2 - imp.ny;
                impAcc.x += 0.22f * imp.intensity * dx * bell;
                impAcc.y -= 0.22f * imp.intensity * dy * bell;
                impAcc.z -= 0.12f * imp.intensity * bell;
                impOmega.x += 0.08f * imp.intensity * dy * bell;
                impOmega.y += 0.08f * imp.intensity * dx * bell;
            }
        }
    }
    impulseCount_ = alive;

    // 4. Compute tracking angular velocity omega so q(t) strictly integrates omega(t)
    Quat qTarget = eulerToQuat(targetPitch, targetRoll, targetYaw);
    Quat qErr = quatMul(quatConj(q_), qTarget);
    if (qErr.w < 0.0f) {
        qErr.w = -qErr.w;
        qErr.x = -qErr.x;
        qErr.y = -qErr.y;
        qErr.z = -qErr.z;
    }
    float kp = (preset_ == Preset::Shake) ? 14.0f : 6.0f;
    omega_.x = kp * 2.0f * qErr.x + impOmega.x + shakeOmega.x;
    omega_.y = kp * 2.0f * qErr.y + impOmega.y + shakeOmega.y;
    omega_.z = kp * 2.0f * qErr.z + impOmega.z + shakeOmega.z;

    // Exact quaternion kinematics: dq/dt = 0.5 * q * (0, omega)
    Quat qOmega{0.0f, omega_.x, omega_.y, omega_.z};
    Quat dq = quatMul(q_, qOmega);
    q_.w += 0.5f * dt * dq.w;
    q_.x += 0.5f * dt * dq.x;
    q_.y += 0.5f * dt * dq.y;
    q_.z += 0.5f * dt * dq.z;
    q_ = normalizeQuat(q_);

    // Game rotation vector tracks the same angular rate without geomagnetic yaw anchor
    Quat dqGame = quatMul(qGame_, qOmega);
    qGame_.w += 0.5f * dt * dqGame.w;
    qGame_.x += 0.5f * dt * dqGame.x;
    qGame_.y += 0.5f * dt * dqGame.y;
    qGame_.z += 0.5f * dt * dqGame.z;
    qGame_ = normalizeQuat(qGame_);

    // 5. Derive physically consistent body-frame gravity, magnetic field, and linear acceleration
    gravity_ = rotateInverse(q_, {0.0f, 0.0f, kGravity});
    mag_ = rotateInverse(q_, worldMag_);

    linearAcc_.x = ouAcc_.x + gaitAcc.x + impAcc.x + shakeAcc.x;
    linearAcc_.y = ouAcc_.y + gaitAcc.y + impAcc.y + shakeAcc.y;
    linearAcc_.z = ouAcc_.z + gaitAcc.z + impAcc.z + shakeAcc.z;

    (void)sqrtDt;
}

bool PhysicsEngine::synthesizeEvent(ASensorEvent& ev, int64_t nowNs, float resolution) {
    std::lock_guard<std::mutex> lk(mu_);
    if (preset_ == Preset::Passthrough) {
        return false;
    }

    // Expire old overrides
    int liveOvr = 0;
    for (int i = 0; i < overrideCount_; ++i) {
        if (overrides_[i].expiresAtNs == 0 || nowNs < overrides_[i].expiresAtNs) {
            overrides_[liveOvr++] = overrides_[i];
        }
    }
    overrideCount_ = liveOvr;

    // Check explicit per-sensor override first
    for (int i = 0; i < overrideCount_; ++i) {
        if (overrides_[i].type == ev.type) {
            for (int k = 0; k < overrides_[i].count; ++k) {
                ev.data[k] = overrides_[i].values[k];
            }
            return true;
        }
    }

    // Never touch vendor-private sensors (>= 65536)
    if (ev.type >= 65536) {
        return false;
    }

    // Respect step ownership policy so external step simulators remain 100% compatible
    if (ev.type == kTypeStepCounter || ev.type == kTypeStepDetector) {
        if (stepMode_ == StepMode::Passthrough) {
            return false;
        }
    }

    stepLocked(nowNs);
    float ns = noiseScale_;

    switch (ev.type) {
        case kTypeAccelerometer: {
            float s = 0.008f * ns;
            ev.acceleration.x = quantize(gravity_.x + linearAcc_.x + s * nextGaussian(), resolution);
            ev.acceleration.y = quantize(gravity_.y + linearAcc_.y + s * nextGaussian(), resolution);
            ev.acceleration.z = quantize(gravity_.z + linearAcc_.z + s * nextGaussian(), resolution);
            ev.acceleration.status = kAccuracyHigh;
            return true;
        }
        case kTypeAccelerometerUncalibrated: {
            float s = 0.008f * ns;
            float ax = gravity_.x + linearAcc_.x + s * nextGaussian();
            float ay = gravity_.y + linearAcc_.y + s * nextGaussian();
            float az = gravity_.z + linearAcc_.z + s * nextGaussian();
            ev.data[0] = quantize(ax + biasAcc_.x, resolution);
            ev.data[1] = quantize(ay + biasAcc_.y, resolution);
            ev.data[2] = quantize(az + biasAcc_.z, resolution);
            ev.data[3] = biasAcc_.x;
            ev.data[4] = biasAcc_.y;
            ev.data[5] = biasAcc_.z;
            return true;
        }
        case kTypeGravity: {
            float s = 0.002f * ns;
            ev.acceleration.x = quantize(gravity_.x + s * nextGaussian(), resolution);
            ev.acceleration.y = quantize(gravity_.y + s * nextGaussian(), resolution);
            ev.acceleration.z = quantize(gravity_.z + s * nextGaussian(), resolution);
            ev.acceleration.status = kAccuracyHigh;
            return true;
        }
        case kTypeLinearAcceleration: {
            float s = 0.006f * ns;
            ev.acceleration.x = quantize(linearAcc_.x + s * nextGaussian(), resolution);
            ev.acceleration.y = quantize(linearAcc_.y + s * nextGaussian(), resolution);
            ev.acceleration.z = quantize(linearAcc_.z + s * nextGaussian(), resolution);
            ev.acceleration.status = kAccuracyHigh;
            return true;
        }
        case kTypeGyroscope: {
            float s = 0.0012f * ns;
            ev.vector.x = quantize(omega_.x + s * nextGaussian(), resolution);
            ev.vector.y = quantize(omega_.y + s * nextGaussian(), resolution);
            ev.vector.z = quantize(omega_.z + s * nextGaussian(), resolution);
            ev.vector.status = kAccuracyHigh;
            return true;
        }
        case kTypeGyroscopeUncalibrated: {
            float s = 0.0012f * ns;
            float gx = omega_.x + s * nextGaussian();
            float gy = omega_.y + s * nextGaussian();
            float gz = omega_.z + s * nextGaussian();
            ev.data[0] = quantize(gx + biasGyro_.x, resolution);
            ev.data[1] = quantize(gy + biasGyro_.y, resolution);
            ev.data[2] = quantize(gz + biasGyro_.z, resolution);
            ev.data[3] = biasGyro_.x;
            ev.data[4] = biasGyro_.y;
            ev.data[5] = biasGyro_.z;
            return true;
        }
        case kTypeMagneticField: {
            float s = 0.12f * ns;
            ev.magnetic.x = quantize(mag_.x + s * nextGaussian(), resolution);
            ev.magnetic.y = quantize(mag_.y + s * nextGaussian(), resolution);
            ev.magnetic.z = quantize(mag_.z + s * nextGaussian(), resolution);
            ev.magnetic.status = kAccuracyHigh;
            return true;
        }
        case kTypeMagneticFieldUncalibrated: {
            float s = 0.12f * ns;
            float mx = mag_.x + s * nextGaussian();
            float my = mag_.y + s * nextGaussian();
            float mz = mag_.z + s * nextGaussian();
            ev.data[0] = quantize(mx + biasMag_.x, resolution);
            ev.data[1] = quantize(my + biasMag_.y, resolution);
            ev.data[2] = quantize(mz + biasMag_.z, resolution);
            ev.data[3] = biasMag_.x;
            ev.data[4] = biasMag_.y;
            ev.data[5] = biasMag_.z;
            return true;
        }
        case kTypeRotationVector: {
            ev.data[0] = q_.x;
            ev.data[1] = q_.y;
            ev.data[2] = q_.z;
            ev.data[3] = q_.w;
            ev.data[4] = 0.045f; // estimated heading accuracy (rad)
            return true;
        }
        case kTypeGameRotationVector: {
            ev.data[0] = qGame_.x;
            ev.data[1] = qGame_.y;
            ev.data[2] = qGame_.z;
            ev.data[3] = qGame_.w;
            return true;
        }
        case kTypeGeomagneticRotationVector: {
            ev.data[0] = q_.x;
            ev.data[1] = q_.y;
            ev.data[2] = q_.z;
            ev.data[3] = q_.w;
            ev.data[4] = 0.11f;
            return true;
        }
        case kTypeOrientation: {
            Vec3 deg = quatToAndroidOrientationDeg(q_);
            ev.vector.x = deg.x;
            ev.vector.y = deg.y;
            ev.vector.z = deg.z;
            ev.vector.status = kAccuracyHigh;
            return true;
        }
        case kTypeLight: {
            float lux = std::max(0.0f, pose_.lux + ouLux_ + 0.8f * ns * nextGaussian());
            ev.light = quantize(lux, resolution);
            return true;
        }
        case kTypeProximity: {
            ev.distance = pose_.proximity;
            return true;
        }
        case kTypePressure: {
            ev.pressure = pose_.pressure + ouPressure_;
            return true;
        }
        case kTypeRelativeHumidity: {
            ev.relative_humidity = 48.0f + 0.3f * ns * nextGaussian();
            return true;
        }
        case kTypeAmbientTemperature: {
            ev.temperature = 24.5f + 0.05f * ns * nextGaussian();
            return true;
        }
        case kTypeDeviceOrientation: {
            ev.data[0] = static_cast<float>(pose_.deviceOrientation);
            return true;
        }
        case kTypeStepCounter: {
            ev.u64.step_counter = stepCount_;
            return true;
        }
        case kTypeStepDetector: {
            ev.data[0] = 1.0f;
            return true;
        }
        case kTypeStationaryDetect: {
            ev.data[0] = (preset_ == Preset::DeskTouch) ? 1.0f : 0.0f;
            return true;
        }
        case kTypeMotionDetect:
        case kTypeSignificantMotion:
        case kTypeTiltDetector: {
            ev.data[0] = (preset_ != Preset::DeskTouch) ? 1.0f : 0.0f;
            return true;
        }
        default:
            return false;
    }
}

bool PhysicsEngine::consumePendingStep(uint64_t& outStepCount) {
    std::lock_guard<std::mutex> lk(mu_);
    if (!pendingStepTick_ || stepMode_ != StepMode::Override) {
        return false;
    }
    pendingStepTick_ = false;
    outStepCount = stepCount_;
    return true;
}

PhysicsSnapshot PhysicsEngine::snapshot(int64_t nowNs) {
    std::lock_guard<std::mutex> lk(mu_);
    stepLocked(nowNs);
    PhysicsSnapshot s;
    s.timestampNs = nowNs;
    s.preset = preset_;
    s.stepMode = stepMode_;
    s.directChannelPolicy = directPolicy_;
    s.noiseScale = noiseScale_;
    s.q = q_;
    s.gyro = omega_;
    s.gravity = gravity_;
    s.linearAcc = linearAcc_;
    s.acc = {gravity_.x + linearAcc_.x, gravity_.y + linearAcc_.y, gravity_.z + linearAcc_.z};
    s.mag = mag_;
    s.orientationDeg = quatToAndroidOrientationDeg(q_);
    s.lux = std::max(0.0f, pose_.lux + ouLux_);
    s.proximity = pose_.proximity;
    s.pressure = pose_.pressure + ouPressure_;
    s.deviceOrientation = pose_.deviceOrientation;
    s.stepCount = stepCount_;
    return s;
}

} // namespace sensemu
