#include "physics/physics_engine.h"
#include "ml/touchip_stream.h"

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

// Complete Android standard Sensor.TYPE_* constants (API 1..35)
constexpr int32_t kTypeAccelerometer = 1;
constexpr int32_t kTypeMagneticField = 2;
constexpr int32_t kTypeOrientation = 3;
constexpr int32_t kTypeGyroscope = 4;
constexpr int32_t kTypeLight = 5;
constexpr int32_t kTypePressure = 6;
constexpr int32_t kTypeTemperatureLegacy = 7;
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
constexpr int32_t kTypeHeartRate = 21;
constexpr int32_t kTypeTiltDetector = 22;
constexpr int32_t kTypeWakeGesture = 23;
constexpr int32_t kTypeGlanceGesture = 24;
constexpr int32_t kTypePickUpGesture = 25;
constexpr int32_t kTypeWristTiltGesture = 26;
constexpr int32_t kTypeDeviceOrientation = 27;
constexpr int32_t kTypePose6Dof = 28;
constexpr int32_t kTypeStationaryDetect = 29;
constexpr int32_t kTypeMotionDetect = 30;
constexpr int32_t kTypeHeartBeat = 31;
constexpr int32_t kTypeLowLatencyOffbodyDetect = 34;
constexpr int32_t kTypeAccelerometerUncalibrated = 35;
constexpr int32_t kTypeHingeAngle = 36;
constexpr int32_t kTypeHeadTracker = 37;
constexpr int32_t kTypeHeading = 40;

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

    // Slight per-boot natural personalization so devices don't look identical
    pose_.yawDeg = 10.0f + 340.0f * nextUniform();
    pose_.pitchDeg = 44.0f + 8.0f * (nextUniform() - 0.5f);
    pose_.rollDeg = -3.0f + 4.0f * (nextUniform() - 0.5f);
    pose_.lux = 180.0f + 160.0f * nextUniform();
    stepCount_ = 1600 + static_cast<uint64_t>(nextUniform() * 3200.0f);

    biasAcc_ = {0.03f * nextGaussian(), 0.03f * nextGaussian(), 0.04f * nextGaussian()};
    biasGyro_ = {0.002f * nextGaussian(), 0.002f * nextGaussian(), 0.002f * nextGaussian()};
    biasMag_ = {15.0f * nextGaussian(), 15.0f * nextGaussian(), 15.0f * nextGaussian()};

    q_ = eulerToQuat(pose_.pitchDeg * kDeg2Rad, pose_.rollDeg * kDeg2Rad, pose_.yawDeg * kDeg2Rad);
    qGame_ = eulerToQuat(pose_.pitchDeg * kDeg2Rad, pose_.rollDeg * kDeg2Rad, 0.0f);
    prevQ_ = q_;
    gravity_ = rotateInverse(q_, {0.0f, 0.0f, kGravity});
    mag_ = rotateInverse(q_, worldMag_);
    nextShiftNs_ = originNs_ + 3500000000LL;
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
        if (preset == Preset::DeskTouch) {
            pose_.pitchDeg = 0.6f;
            pose_.rollDeg = -0.4f;
        } else if (preset == Preset::HandheldBrowse && pose_.pitchDeg < 12.0f) {
            pose_.pitchDeg = 46.0f;
            pose_.rollDeg = -3.0f;
        } else if (preset == Preset::HandheldWalk && pose_.pitchDeg < 12.0f) {
            pose_.pitchDeg = 41.0f;
            pose_.rollDeg = -2.0f;
        }
    }
    preset_ = preset;
    onChangeDirty_ = true;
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
    onChangeDirty_ = true;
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
    {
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
            for (int i = 1; i < kMaxImpulses; ++i) impulses_[i - 1] = impulses_[i];
            impulses_[kMaxImpulses - 1] = ev;
        }
    }
    TouchipStream::instance().onImpulse(kind, nx, ny, nx2, ny2, durationMs);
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
    onChangeDirty_ = true;
}

void PhysicsEngine::notifyExternalStep() {
    std::lock_guard<std::mutex> lk(mu_);
    extStepPulse_ = 1.0f;
}

void PhysicsEngine::setOverride(int32_t sensorType, const float* values, int count, int durationMs) {
    std::lock_guard<std::mutex> lk(mu_);
    int n = std::clamp(count, 0, 6);
    int64_t expNs = durationMs > 0 ? nowBoottimeNs() + static_cast<int64_t>(durationMs) * 1000000LL : 0;
    onChangeDirty_ = true;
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
            onChangeDirty_ = true;
            return;
        }
    }
}

void PhysicsEngine::clearAllOverrides() {
    std::lock_guard<std::mutex> lk(mu_);
    overrideCount_ = 0;
    onChangeDirty_ = true;
}

float PhysicsEngine::nextUniform() {
    uint64_t x = rngState_;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rngState_ = x;
    uint64_t v = x * 0x2545F4914F6CDD1DULL;
    return static_cast<float>((v >> 40) + 1) / static_cast<float>((1ULL << 24) + 2);
}

float PhysicsEngine::nextGaussian() {
    float u1 = nextUniform();
    float u2 = nextUniform();
    return std::sqrt(-2.0f * std::log(u1)) * std::cos(2.0f * kPi * u2);
}

float PhysicsEngine::quantizeAndClamp(float v, float resolution, float maxRange) {
    if (maxRange > 1e-5f) {
        v = std::clamp(v, -maxRange, maxRange);
    }
    if (resolution > 1e-7f) {
        v = std::round(v / resolution) * resolution;
    }
    return v;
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
    float cz = std::cos(yawRad * 0.5f), sz = std::sin(yawRad * 0.5f);
    float cx = std::cos(pitchRad * 0.5f), sx = std::sin(pitchRad * 0.5f);
    float cy = std::cos(rollRad * 0.5f), sy = std::sin(rollRad * 0.5f);

    Quat qz{cz, 0.0f, 0.0f, sz};
    Quat qx{cx, sx, 0.0f, 0.0f};
    Quat qy{cy, 0.0f, sy, 0.0f};
    return normalizeQuat(quatMul(quatMul(qz, qx), qy));
}

Vec3 PhysicsEngine::rotateInverse(const Quat& q, const Vec3& v) {
    Quat qv{0.0f, v.x, v.y, v.z};
    Quat r = quatMul(quatMul(quatConj(q), qv), q);
    return {r.x, r.y, r.z};
}

Vec3 PhysicsEngine::quatToAndroidOrientationDeg(const Quat& q) {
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

    if (preset_ == Preset::Shake && shakeEndNs_ > 0 && nowNs >= shakeEndNs_) {
        preset_ = returnPreset_;
        shakeEndNs_ = 0;
        onChangeDirty_ = true;
    }

    int64_t dtNs = nowNs - lastStepNs_;
    if (dtNs < 500000LL) {
        return;
    }
    float dt = std::min(static_cast<float>(dtNs) * 1e-9f, 0.1f);
    lastStepNs_ = nowNs;

    float t = static_cast<float>(nowNs - originNs_) * 1e-9f;
    float ns = noiseScale_;

    // 1. Multi-timescale pink-like OU stochastic wander (slow posture + mid sway + fine tremor)
    auto ouStep = [&](float& x, float tau, float sigma) {
        float decay = std::exp(-dt / tau);
        x = x * decay + sigma * std::sqrt(std::max(0.0f, 1.0f - decay * decay)) * nextGaussian();
    };

    float slowAngS = 0.055f * ns;
    float midAngS = 0.032f * ns;
    float fastAngS = 0.008f * ns;
    float slowAccS = 0.18f * ns;
    float fastAccS = 0.07f * ns;

    if (preset_ == Preset::DeskTouch) {
        slowAngS = 0.0012f * ns;
        midAngS = 0.0008f * ns;
        fastAngS = 0.0005f * ns;
        slowAccS = 0.006f * ns;
        fastAccS = 0.004f * ns;
    } else if (preset_ == Preset::HandheldWalk) {
        slowAngS = 0.075f * ns;
        midAngS = 0.055f * ns;
        fastAngS = 0.016f * ns;
        slowAccS = 0.35f * ns;
        fastAccS = 0.15f * ns;
    }

    ouStep(ouSlowAng_.x, 4.5f, slowAngS);
    ouStep(ouSlowAng_.y, 5.2f, slowAngS);
    ouStep(ouSlowAng_.z, 6.8f, slowAngS * 1.4f);
    ouStep(ouMidAng_.x, 0.95f, midAngS);
    ouStep(ouMidAng_.y, 1.15f, midAngS);
    ouStep(ouMidAng_.z, 1.35f, midAngS);
    ouStep(ouFastAng_.x, 0.08f, fastAngS);
    ouStep(ouFastAng_.y, 0.09f, fastAngS);
    ouStep(ouFastAng_.z, 0.10f, fastAngS);

    ouStep(ouSlowAcc_.x, 0.55f, slowAccS);
    ouStep(ouSlowAcc_.y, 0.55f, slowAccS);
    ouStep(ouSlowAcc_.z, 0.45f, slowAccS);
    ouStep(ouFastAcc_.x, 0.06f, fastAccS);
    ouStep(ouFastAcc_.y, 0.06f, fastAccS);
    ouStep(ouFastAcc_.z, 0.06f, fastAccS);

    ouStep(ouLux_, 6.0f, 14.0f * ns);
    ouStep(ouPressure_, 25.0f, 0.05f * ns);

    // Ultra-slow thermal bias drift (MEMS characteristic)
    ouStep(biasGyro_.x, 120.0f, 0.0004f);
    ouStep(biasGyro_.y, 120.0f, 0.0004f);
    ouStep(biasGyro_.z, 120.0f, 0.0004f);

    // Occasional natural hand grip micro-reposition (every 3.5..8.5s)
    if (preset_ == Preset::HandheldBrowse || preset_ == Preset::HandheldWalk) {
        if (nowNs >= nextShiftNs_) {
            shiftOffsetRad_.x = (nextUniform() - 0.5f) * 10.0f * kDeg2Rad; // +-5 deg pitch
            shiftOffsetRad_.y = (nextUniform() - 0.5f) * 8.0f * kDeg2Rad;  // +-4 deg roll
            shiftOffsetRad_.z = (nextUniform() - 0.5f) * 14.0f * kDeg2Rad; // +-7 deg yaw
            nextShiftNs_ = nowNs + static_cast<int64_t>((3.5f + 5.0f * nextUniform()) * 1e9f);
        }
    } else {
        shiftOffsetRad_ = {0.0f, 0.0f, 0.0f};
    }

    // 2. Target orientation & preset-specific kinematics
    float targetPitch = pose_.pitchDeg * kDeg2Rad + shiftOffsetRad_.x;
    float targetRoll = pose_.rollDeg * kDeg2Rad + shiftOffsetRad_.y;
    float targetYaw = pose_.yawDeg * kDeg2Rad + shiftOffsetRad_.z;

    Vec3 gaitAcc{0.0f, 0.0f, 0.0f};
    Vec3 shakeOmega{0.0f, 0.0f, 0.0f};
    Vec3 shakeAcc{0.0f, 0.0f, 0.0f};

    if (preset_ == Preset::HandheldBrowse) {
        // Natural breathing (~0.24 Hz) + incommensurate wrist drift + physiological tremor
        targetPitch += 0.028f * std::sin(2.0f * kPi * 0.24f * t)
                     + 0.012f * std::sin(2.0f * kPi * 0.67f * t + 1.1f)
                     + ouSlowAng_.x + ouMidAng_.x + ouFastAng_.x;
        targetRoll  += 0.024f * std::sin(2.0f * kPi * 0.17f * t + 0.5f)
                     + 0.011f * std::sin(2.0f * kPi * 0.59f * t + 2.3f)
                     + ouSlowAng_.y + ouMidAng_.y + ouFastAng_.y;
        targetYaw   += 0.032f * std::sin(2.0f * kPi * 0.11f * t + 0.8f)
                     + ouSlowAng_.z + ouMidAng_.z + ouFastAng_.z;
    } else if (preset_ == Preset::HandheldWalk) {
        // Asymmetric human gait with step-to-step cadence & amplitude jitter
        walkPhase_ += 2.0f * kPi * walkFreqHz_ * dt;
        if (walkPhase_ >= 2.0f * kPi) {
            walkPhase_ -= 2.0f * kPi;
            walkFootSign_ = -walkFootSign_;
            walkFreqHz_ = std::clamp(1.82f + 0.11f * nextGaussian(), 1.55f, 2.15f);
            walkAmpScale_ = std::clamp(1.0f + 0.16f * nextGaussian(), 0.72f, 1.32f);
            if (stepMode_ == StepMode::Override) {
                stepCount_ += 1;
                pendingStepTick_ = true;
            }
        }
        // Asymmetric heel-strike impulse shape (sharper peak around phase ~ 0.9 rad, softer recovery)
        float heelStrike = std::exp(-std::pow((walkPhase_ - 0.9f) / 0.55f, 2.0f));
        float pushOff = std::exp(-std::pow((walkPhase_ - 4.1f) / 0.75f, 2.0f));
        float amp = walkAmpScale_;

        targetPitch += (0.068f * std::sin(walkPhase_) + 0.025f * heelStrike) * amp
                     + ouSlowAng_.x + ouMidAng_.x + ouFastAng_.x;
        targetRoll  += (0.055f * walkFootSign_ * std::sin(walkPhase_ * 0.5f + 0.3f)) * amp
                     + ouSlowAng_.y + ouMidAng_.y + ouFastAng_.y;
        targetYaw   += (0.042f * walkFootSign_ * std::cos(walkPhase_ * 0.5f)) * amp
                     + ouSlowAng_.z + ouMidAng_.z + ouFastAng_.z;

        // Vertical bounce with sharp heel strike + asymmetric lateral sway per foot
        gaitAcc.y = amp * (2.6f * heelStrike - 1.15f * std::cos(walkPhase_) + 0.65f * pushOff);
        gaitAcc.z = amp * (1.15f * heelStrike - 0.55f * std::sin(walkPhase_));
        gaitAcc.x = amp * walkFootSign_ * (0.78f * std::sin(walkPhase_) + 0.32f * heelStrike);

        // Advance world position slowly for POSE_6DOF
        prevPosition_ = position_;
        position_.y += 1.25f * dt;
    } else if (preset_ == Preset::DeskTouch) {
        targetPitch += ouSlowAng_.x + ouFastAng_.x;
        targetRoll  += ouSlowAng_.y + ouFastAng_.y;
        targetYaw   += ouSlowAng_.z + ouFastAng_.z;
    } else if (preset_ == Preset::Shake) {
        float f = 3.35f + 0.25f * std::sin(1.7f * t);
        float s = std::sin(2.0f * kPi * f * t);
        float c = std::cos(2.0f * kPi * f * t);
        float k = shakeIntensity_;
        targetRoll += 0.38f * k * s;
        targetPitch += 0.20f * k * c;
        shakeOmega.z = 4.4f * k * c;
        shakeOmega.y = 2.8f * k * s;
        shakeAcc.x = 14.8f * k * s;
        shakeAcc.y = 5.4f * k * c;
        shakeAcc.z = 3.9f * k * std::sin(2.0f * kPi * (f * 1.27f) * t);
    }

    if (extStepPulse_ > 0.01f) {
        gaitAcc.y += 1.1f * extStepPulse_;
        gaitAcc.z += 0.45f * extStepPulse_;
        extStepPulse_ *= std::exp(-dt / 0.16f);
    }

    // 3. Active touch / swipe impulses
    Vec3 impOmega{0.0f, 0.0f, 0.0f};
    Vec3 impAcc{0.0f, 0.0f, 0.0f};
    int alive = 0;
    for (int i = 0; i < impulseCount_; ++i) {
        const auto& imp = impulses_[i];
        int64_t ageNs = nowNs - imp.startNs;
        if (ageNs < 0 || ageNs > imp.durationNs + 90000000LL) {
            continue;
        }
        impulses_[alive++] = imp;
        float ageSec = static_cast<float>(ageNs) * 1e-9f;
        float durSec = std::max(0.02f, static_cast<float>(imp.durationNs) * 1e-9f);

        if (imp.kind == 0) {
            float env = std::exp(-ageSec / 0.036f) * std::sin(2.0f * kPi * 13.5f * ageSec);
            float armX = (imp.nx - 0.5f) * 2.0f;
            float armY = (0.5f - imp.ny) * 2.0f;
            impAcc.z -= 0.72f * imp.intensity * env;
            impAcc.x += 0.14f * imp.intensity * armX * env;
            impAcc.y += 0.14f * imp.intensity * armY * env;
            impOmega.x -= 0.18f * imp.intensity * armY * env;
            impOmega.y += 0.15f * imp.intensity * armX * env;
        } else if (imp.kind == 1) {
            if (ageSec <= durSec) {
                float u = ageSec / durSec;
                float bell = std::sin(kPi * u);
                float dx = imp.nx2 - imp.nx;
                float dy = imp.ny2 - imp.ny;
                impAcc.x += 0.34f * imp.intensity * dx * bell;
                impAcc.y -= 0.34f * imp.intensity * dy * bell;
                impAcc.z -= 0.18f * imp.intensity * bell;
                impOmega.x += 0.14f * imp.intensity * dy * bell;
                impOmega.y += 0.14f * imp.intensity * dx * bell;
            }
        }
    }
    impulseCount_ = alive;

    // 4. Exact quaternion kinematics: dq/dt = 0.5 * q * (0, omega)
    // When TouchIP unified streaming ML model is active (for non-Shake presets),
    // it drives BOTH Idle and Touch linearAcc & gyro seamlessly with a gentle posture anchor!
    Vec3 mlAcc{0.0f, 0.0f, 0.0f};
    Vec3 mlGyro{0.0f, 0.0f, 0.0f};
    bool useMlStream = (preset_ != Preset::Shake) &&
                       TouchipStream::instance().sample(nowNs, preset_, pose_.deviceOrientation, mlAcc, mlGyro);

    Quat qTarget = useMlStream
        ? eulerToQuat(pose_.pitchDeg * kDeg2Rad + shiftOffsetRad_.x,
                      pose_.rollDeg * kDeg2Rad + shiftOffsetRad_.y,
                      pose_.yawDeg * kDeg2Rad + shiftOffsetRad_.z)
        : eulerToQuat(targetPitch, targetRoll, targetYaw);
    Quat qErr = quatMul(quatConj(q_), qTarget);
    if (qErr.w < 0.0f) {
        qErr.w = -qErr.w;
        qErr.x = -qErr.x;
        qErr.y = -qErr.y;
        qErr.z = -qErr.z;
    }

    if (useMlStream) {
        // Gentle anchor spring (kp=0.85) prevents long-term drift without damping ML dynamics
        constexpr float kMlAnchorKp = 0.85f;
        omega_.x = kMlAnchorKp * 2.0f * qErr.x + mlGyro.x * ns;
        omega_.y = kMlAnchorKp * 2.0f * qErr.y + mlGyro.y * ns;
        omega_.z = kMlAnchorKp * 2.0f * qErr.z + mlGyro.z * ns;
    } else {
        float kp = (preset_ == Preset::Shake) ? 14.0f : 4.2f;
        omega_.x = kp * 2.0f * qErr.x + impOmega.x + shakeOmega.x;
        omega_.y = kp * 2.0f * qErr.y + impOmega.y + shakeOmega.y;
        omega_.z = kp * 2.0f * qErr.z + impOmega.z + shakeOmega.z;
    }

    prevQ_ = q_;
    Quat qOmega{0.0f, omega_.x, omega_.y, omega_.z};
    Quat dq = quatMul(q_, qOmega);
    q_.w += 0.5f * dt * dq.w;
    q_.x += 0.5f * dt * dq.x;
    q_.y += 0.5f * dt * dq.y;
    q_.z += 0.5f * dt * dq.z;
    q_ = normalizeQuat(q_);

    Quat dqGame = quatMul(qGame_, qOmega);
    qGame_.w += 0.5f * dt * dqGame.w;
    qGame_.x += 0.5f * dt * dqGame.x;
    qGame_.y += 0.5f * dt * dqGame.y;
    qGame_.z += 0.5f * dt * dqGame.z;
    qGame_ = normalizeQuat(qGame_);

    // 5. Physically consistent derived vectors
    gravity_ = rotateInverse(q_, {0.0f, 0.0f, kGravity});
    mag_ = rotateInverse(q_, worldMag_);

    if (useMlStream) {
        linearAcc_.x = mlAcc.x * ns;
        linearAcc_.y = mlAcc.y * ns;
        linearAcc_.z = mlAcc.z * ns;
    } else {
        linearAcc_.x = ouSlowAcc_.x + ouFastAcc_.x + gaitAcc.x + impAcc.x + shakeAcc.x;
        linearAcc_.y = ouSlowAcc_.y + ouFastAcc_.y + gaitAcc.y + impAcc.y + shakeAcc.y;
        linearAcc_.z = ouSlowAcc_.z + ouFastAcc_.z + gaitAcc.z + impAcc.z + shakeAcc.z;
    }
}

bool PhysicsEngine::synthesizeEvent(ASensorEvent& ev, int64_t nowNs, float resolution, float maxRange) {
    std::lock_guard<std::mutex> lk(mu_);
    if (preset_ == Preset::Passthrough) {
        return false;
    }

    int liveOvr = 0;
    for (int i = 0; i < overrideCount_; ++i) {
        if (overrides_[i].expiresAtNs == 0 || nowNs < overrides_[i].expiresAtNs) {
            overrides_[liveOvr++] = overrides_[i];
        }
    }
    overrideCount_ = liveOvr;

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

    // Respect step ownership policy for full compatibility with external step/location modules
    if (ev.type == kTypeStepCounter || ev.type == kTypeStepDetector) {
        if (stepMode_ == StepMode::Passthrough) {
            return false;
        }
    }

    stepLocked(nowNs);
    float ns = noiseScale_;

    switch (ev.type) {
        case kTypeAccelerometer: {
            float s = 0.012f * ns;
            ev.acceleration.x = quantizeAndClamp(gravity_.x + linearAcc_.x + s * nextGaussian(), resolution, maxRange);
            ev.acceleration.y = quantizeAndClamp(gravity_.y + linearAcc_.y + s * nextGaussian(), resolution, maxRange);
            ev.acceleration.z = quantizeAndClamp(gravity_.z + linearAcc_.z + s * nextGaussian(), resolution, maxRange);
            ev.acceleration.status = kAccuracyHigh;
            return true;
        }
        case kTypeAccelerometerUncalibrated: {
            float s = 0.012f * ns;
            float ax = gravity_.x + linearAcc_.x + s * nextGaussian();
            float ay = gravity_.y + linearAcc_.y + s * nextGaussian();
            float az = gravity_.z + linearAcc_.z + s * nextGaussian();
            ev.data[0] = quantizeAndClamp(ax + biasAcc_.x, resolution, maxRange);
            ev.data[1] = quantizeAndClamp(ay + biasAcc_.y, resolution, maxRange);
            ev.data[2] = quantizeAndClamp(az + biasAcc_.z, resolution, maxRange);
            ev.data[3] = biasAcc_.x;
            ev.data[4] = biasAcc_.y;
            ev.data[5] = biasAcc_.z;
            return true;
        }
        case kTypeGravity: {
            float s = 0.003f * ns;
            ev.acceleration.x = quantizeAndClamp(gravity_.x + s * nextGaussian(), resolution, maxRange);
            ev.acceleration.y = quantizeAndClamp(gravity_.y + s * nextGaussian(), resolution, maxRange);
            ev.acceleration.z = quantizeAndClamp(gravity_.z + s * nextGaussian(), resolution, maxRange);
            ev.acceleration.status = kAccuracyHigh;
            return true;
        }
        case kTypeLinearAcceleration: {
            float s = 0.009f * ns;
            ev.acceleration.x = quantizeAndClamp(linearAcc_.x + s * nextGaussian(), resolution, maxRange);
            ev.acceleration.y = quantizeAndClamp(linearAcc_.y + s * nextGaussian(), resolution, maxRange);
            ev.acceleration.z = quantizeAndClamp(linearAcc_.z + s * nextGaussian(), resolution, maxRange);
            ev.acceleration.status = kAccuracyHigh;
            return true;
        }
        case kTypeGyroscope: {
            float s = 0.0022f * ns;
            ev.vector.x = quantizeAndClamp(omega_.x + s * nextGaussian(), resolution, maxRange);
            ev.vector.y = quantizeAndClamp(omega_.y + s * nextGaussian(), resolution, maxRange);
            ev.vector.z = quantizeAndClamp(omega_.z + s * nextGaussian(), resolution, maxRange);
            ev.vector.status = kAccuracyHigh;
            return true;
        }
        case kTypeGyroscopeUncalibrated: {
            float s = 0.0022f * ns;
            float gx = omega_.x + s * nextGaussian();
            float gy = omega_.y + s * nextGaussian();
            float gz = omega_.z + s * nextGaussian();
            ev.data[0] = quantizeAndClamp(gx + biasGyro_.x, resolution, maxRange);
            ev.data[1] = quantizeAndClamp(gy + biasGyro_.y, resolution, maxRange);
            ev.data[2] = quantizeAndClamp(gz + biasGyro_.z, resolution, maxRange);
            ev.data[3] = biasGyro_.x;
            ev.data[4] = biasGyro_.y;
            ev.data[5] = biasGyro_.z;
            return true;
        }
        case kTypeMagneticField: {
            float s = 0.16f * ns;
            ev.magnetic.x = quantizeAndClamp(mag_.x + s * nextGaussian(), resolution, maxRange);
            ev.magnetic.y = quantizeAndClamp(mag_.y + s * nextGaussian(), resolution, maxRange);
            ev.magnetic.z = quantizeAndClamp(mag_.z + s * nextGaussian(), resolution, maxRange);
            ev.magnetic.status = kAccuracyHigh;
            return true;
        }
        case kTypeMagneticFieldUncalibrated: {
            float s = 0.16f * ns;
            float mx = mag_.x + s * nextGaussian();
            float my = mag_.y + s * nextGaussian();
            float mz = mag_.z + s * nextGaussian();
            ev.data[0] = quantizeAndClamp(mx + biasMag_.x, resolution, maxRange);
            ev.data[1] = quantizeAndClamp(my + biasMag_.y, resolution, maxRange);
            ev.data[2] = quantizeAndClamp(mz + biasMag_.z, resolution, maxRange);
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
            ev.data[4] = 0.045f;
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
        case kTypeHeading: {
            Vec3 deg = quatToAndroidOrientationDeg(q_);
            ev.data[0] = deg.x;
            ev.data[1] = 4.5f;
            return true;
        }
        case kTypePose6Dof: {
            Quat dq = quatMul(quatConj(prevQ_), q_);
            ev.data[0] = q_.x;
            ev.data[1] = q_.y;
            ev.data[2] = q_.z;
            ev.data[3] = q_.w;
            ev.data[4] = position_.x;
            ev.data[5] = position_.y;
            ev.data[6] = position_.z;
            ev.data[7] = dq.x;
            ev.data[8] = dq.y;
            ev.data[9] = dq.z;
            ev.data[10] = dq.w;
            ev.data[11] = position_.x - prevPosition_.x;
            ev.data[12] = position_.y - prevPosition_.y;
            ev.data[13] = position_.z - prevPosition_.z;
            ev.data[14] = 1.0f;
            return true;
        }
        case kTypeHeadTracker: {
            Vec3 deg = quatToAndroidOrientationDeg(q_);
            ev.data[0] = deg.y * kDeg2Rad;
            ev.data[1] = deg.z * kDeg2Rad;
            ev.data[2] = deg.x * kDeg2Rad;
            ev.data[3] = omega_.x;
            ev.data[4] = omega_.y;
            ev.data[5] = omega_.z;
            return true;
        }
        case kTypeLight: {
            float lux = std::max(0.0f, pose_.lux + ouLux_ + 1.2f * ns * nextGaussian());
            // Some OEM light drivers report a bogus maxRange <= 1.0f; only clamp when realistic.
            float effMax = (maxRange > 10.0f) ? maxRange : 0.0f;
            ev.light = quantizeAndClamp(lux, resolution, effMax);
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
            ev.relative_humidity = std::clamp(48.0f + 0.4f * ns * nextGaussian(), 10.0f, 95.0f);
            return true;
        }
        case kTypeAmbientTemperature:
        case kTypeTemperatureLegacy: {
            ev.temperature = 24.5f + 0.08f * ns * nextGaussian();
            return true;
        }
        case kTypeHingeAngle: {
            ev.data[0] = pose_.hingeAngleDeg;
            return true;
        }
        case kTypeHeartRate: {
            float hr = pose_.heartRateBpm + (preset_ == Preset::HandheldWalk ? 16.0f : 0.0f) + 1.2f * nextGaussian();
            ev.heart_rate.bpm = std::clamp(hr, 50.0f, 160.0f);
            ev.heart_rate.status = kAccuracyHigh;
            return true;
        }
        case kTypeHeartBeat: {
            ev.data[0] = 0.92f;
            return true;
        }
        case kTypeLowLatencyOffbodyDetect: {
            ev.data[0] = 1.0f; // on-body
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
        case kTypeTiltDetector:
        case kTypeWakeGesture:
        case kTypeGlanceGesture:
        case kTypePickUpGesture:
        case kTypeWristTiltGesture: {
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

bool PhysicsEngine::consumeOnChangeDirty() {
    std::lock_guard<std::mutex> lk(mu_);
    if (!onChangeDirty_) return false;
    onChangeDirty_ = false;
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
