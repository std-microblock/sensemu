#include "hook/sensor_hook.h"

#include <android/sensor.h>
#include <atomic>
#include <cstring>
#include <mutex>
#include <unordered_map>

#include "common/log.h"
#include "physics/physics_engine.h"
#include "shadowhook.h"
#include "xdl.h"

namespace sensemu {

namespace {

// Exported symbol of android::SensorDevice::poll(sensors_event_t*, size_t).
// Upstream of SensorEventConnection::sendEvents: zero collision with any module
// hooking sendEvents, single coherent rewrite per HAL batch, stable Android 10..16+.
constexpr const char* kPollSym =
    "_ZN7android12SensorDevice4pollEP15sensors_event_tm";

constexpr const char* kCreateDirectConnSym =
    "_ZN7android13SensorService28createSensorDirectConnectionERKNS_8String16EijiiPK13native_handle";

constexpr const char* kSensorServiceLib = "libsensorservice.so";

constexpr int32_t kTypeStepCounter = 19;

using PollFn = ssize_t (*)(void* self, ASensorEvent* buffer, size_t count);

using CreateDirectConnFn = void* (*)(void* self, const void* opPackageName, int32_t deviceId,
                                     uint32_t size, int32_t type, int32_t format,
                                     const void* resource);

PollFn g_origPoll = nullptr;
CreateDirectConnFn g_origCreateDirectConn = nullptr;

std::atomic<bool> g_pollHooked{false};
std::atomic<bool> g_directConnHooked{false};
std::atomic<uint64_t> g_totalSeen{0};
std::atomic<uint64_t> g_totalRewritten{0};
std::atomic<uint64_t> g_totalInjected{0};
std::atomic<uint64_t> g_directHits{0};

struct HandleLimits {
    float resolution = 0.0f;
    float maxRange = 0.0f;
};

std::mutex g_metaMu;
std::string g_lastError;
std::vector<HardwareSensorMeta> g_sensors;
std::unordered_map<int32_t, HandleLimits> g_handleLimits;
std::unordered_map<int32_t, std::vector<int32_t>> g_typeHandles;

std::mutex g_directMu;
std::vector<DirectChannelRecord> g_directRecords;
constexpr size_t kMaxDirectRecords = 32;

std::atomic<uint64_t> g_lastExternalStepCount{0};

HandleLimits lookupLimits(int32_t handle) {
    std::lock_guard<std::mutex> lk(g_metaMu);
    auto it = g_handleLimits.find(handle);
    return (it != g_handleLimits.end()) ? it->second : HandleLimits{};
}

ssize_t hookedPoll(void* self, ASensorEvent* buffer, size_t count) {
    if (!g_origPoll) return 0;

    ssize_t n = g_origPoll(self, buffer, count);
    if (n <= 0 || buffer == nullptr) {
        return n;
    }

    g_totalSeen.fetch_add(static_cast<uint64_t>(n), std::memory_order_relaxed);

    auto& engine = PhysicsEngine::instance();
    if (!engine.isActive()) {
        return n;
    }

    int64_t nowNs = PhysicsEngine::nowBoottimeNs();
    uint64_t rewritten = 0;

    for (ssize_t i = 0; i < n; ++i) {
        ASensorEvent& ev = buffer[i];

        if (ev.type == kTypeStepCounter && engine.getStepMode() == StepMode::Passthrough) {
            uint64_t prev = g_lastExternalStepCount.exchange(ev.u64.step_counter, std::memory_order_relaxed);
            if (prev > 0 && ev.u64.step_counter > prev) {
                engine.notifyExternalStep();
            }
            continue;
        }

        int64_t ts = (ev.timestamp > 0) ? ev.timestamp : nowNs;
        auto limits = lookupLimits(ev.sensor);
        if (engine.synthesizeEvent(ev, ts, limits.resolution, limits.maxRange)) {
            ++rewritten;
        }
    }

    if (rewritten > 0) {
        g_totalRewritten.fetch_add(rewritten, std::memory_order_relaxed);
    }

    return n;
}

void* hookedCreateDirectConn(void* self, const void* opPackageName, int32_t deviceId,
                             uint32_t size, int32_t type, int32_t format,
                             const void* resource) {
    auto& engine = PhysicsEngine::instance();
    bool shouldBlock = engine.isActive() &&
                       (engine.getDirectChannelPolicy() == DirectChannelPolicy::Block);

    g_directHits.fetch_add(1, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(g_directMu);
        DirectChannelRecord rec;
        rec.timestampNs = PhysicsEngine::nowBoottimeNs();
        rec.size = static_cast<int32_t>(size);
        rec.channelType = type;
        rec.blocked = shouldBlock;
        if (g_directRecords.size() >= kMaxDirectRecords) {
            g_directRecords.erase(g_directRecords.begin());
        }
        g_directRecords.push_back(rec);
    }

    SEMU_LOGI("DirectChannel request detected: size=%u type=%d format=%d blocked=%d",
              size, type, format, shouldBlock ? 1 : 0);

    if (shouldBlock) {
        return nullptr;
    }
    return g_origCreateDirectConn
        ? g_origCreateDirectConn(self, opPackageName, deviceId, size, type, format, resource)
        : nullptr;
}

} // namespace

bool installSensorHooks() {
    if (g_pollHooked.load(std::memory_order_acquire)) {
        return true;
    }

    // Use UNIQUE mode on SensorDevice::poll (no other module hooks SensorDevice::poll),
    // avoiding hub overhead and guaranteeing direct orig trampoline calls.
    int initRet = shadowhook_init(SHADOWHOOK_MODE_UNIQUE, false);
    if (initRet != 0) {
        int err = shadowhook_get_errno();
        std::lock_guard<std::mutex> lk(g_metaMu);
        g_lastError = std::string("shadowhook_init failed: ") + shadowhook_to_errmsg(err);
        SEMU_LOGE("%s", g_lastError.c_str());
        return false;
    }

    void* lib = xdl_open(kSensorServiceLib, XDL_DEFAULT);
    if (lib == nullptr) {
        std::lock_guard<std::mutex> lk(g_metaMu);
        g_lastError = "xdl_open(libsensorservice.so) failed";
        SEMU_LOGE("%s", g_lastError.c_str());
        return false;
    }

    void* pollAddr = xdl_sym(lib, kPollSym, nullptr);
    if (pollAddr == nullptr) {
        pollAddr = xdl_dsym(lib, kPollSym, nullptr);
    }
    if (pollAddr == nullptr) {
        xdl_close(lib);
        std::lock_guard<std::mutex> lk(g_metaMu);
        g_lastError = "symbol SensorDevice::poll not found in libsensorservice.so";
        SEMU_LOGE("%s", g_lastError.c_str());
        return false;
    }

    void* stub = shadowhook_hook_func_addr(
        pollAddr,
        reinterpret_cast<void*>(hookedPoll),
        reinterpret_cast<void**>(&g_origPoll));

    if (stub == nullptr) {
        int err = shadowhook_get_errno();
        xdl_close(lib);
        std::lock_guard<std::mutex> lk(g_metaMu);
        g_lastError = std::string("hook SensorDevice::poll failed: ") + shadowhook_to_errmsg(err);
        SEMU_LOGE("%s", g_lastError.c_str());
        return false;
    }
    g_pollHooked.store(true, std::memory_order_release);
    SEMU_LOGI("Hooked SensorDevice::poll at %p (orig=%p) successfully",
              pollAddr, reinterpret_cast<void*>(g_origPoll));

    void* dcAddr = xdl_sym(lib, kCreateDirectConnSym, nullptr);
    if (dcAddr == nullptr) {
        dcAddr = xdl_dsym(lib, kCreateDirectConnSym, nullptr);
    }
    if (dcAddr != nullptr) {
        void* dcStub = shadowhook_hook_func_addr(
            dcAddr,
            reinterpret_cast<void*>(hookedCreateDirectConn),
            reinterpret_cast<void**>(&g_origCreateDirectConn));
        if (dcStub != nullptr) {
            g_directConnHooked.store(true, std::memory_order_release);
            SEMU_LOGI("Hooked SensorService::createSensorDirectConnection at %p successfully", dcAddr);
        } else {
            SEMU_LOGW("DirectChannel monitor hook not installed (non-fatal): %s",
                      shadowhook_to_errmsg(shadowhook_get_errno()));
        }
    }
    xdl_close(lib);

    return true;
}

void registerHardwareSensor(const HardwareSensorMeta& meta) {
    std::lock_guard<std::mutex> lk(g_metaMu);
    for (const auto& existing : g_sensors) {
        if (existing.handle == meta.handle) return;
    }
    g_sensors.push_back(meta);
    g_handleLimits[meta.handle] = {meta.resolution, meta.maxRange};
    g_typeHandles[meta.type].push_back(meta.handle);
}

std::vector<HardwareSensorMeta> listHardwareSensors() {
    std::lock_guard<std::mutex> lk(g_metaMu);
    return g_sensors;
}

std::vector<DirectChannelRecord> listDirectChannelRecords() {
    std::lock_guard<std::mutex> lk(g_directMu);
    return g_directRecords;
}

HookStats getHookStats() {
    HookStats s;
    s.sendEventsHooked = g_pollHooked.load(std::memory_order_acquire);
    s.directConnHooked = g_directConnHooked.load(std::memory_order_acquire);
    s.totalEventsSeen = g_totalSeen.load(std::memory_order_relaxed);
    s.totalEventsRewritten = g_totalRewritten.load(std::memory_order_relaxed);
    s.totalEventsInjected = g_totalInjected.load(std::memory_order_relaxed);
    s.directChannelHits = g_directHits.load(std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(g_metaMu);
        s.lastError = g_lastError;
        s.registeredSensors = g_sensors.size();
    }
    return s;
}

} // namespace sensemu
