#include "hook/input_hook.h"

#include <elf.h>
#include <link.h>

#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "common/log.h"
#include "shadowhook.h"
#include "xdl.h"

namespace sensemu {

namespace {

constexpr const char* kInputFlingerLib = "libinputflinger.so";

// AOSP frameworks/native/include/input/Input.h & <android/input.h>
constexpr uint32_t kPolicyFlagInjected = 0x01000000u;     // POLICY_FLAG_INJECTED
constexpr uint32_t kSourceTouchscreen  = 0x00001002u;     // AINPUT_SOURCE_TOUCHSCREEN (0x1000 | 0x2)

// Register layout of MotionEntry::MotionEntry(...) on AArch64 AAPCS64:
//   - Android 14..16+ (with std::shared_ptr<InjectionState> 2nd arg):
//       x0=this, w1=id, x2=&injectionState, x3=eventTime,
//       w4=deviceId, w5=source, w6=displayId, w7=policyFlags
//   - Android 10..13 (without InjectionState arg):
//       x0=this, w1=id, x2=eventTime,
//       w3=deviceId, w4=source, w5=displayId, w6=policyFlags
struct MotionEntryAbi {
    void* addr = nullptr;
    std::string symbolName;
    int deviceIdReg = -1;
    int sourceReg = -1;
    int policyFlagsReg = -1;
};

std::atomic<bool> g_hooked{false};
std::atomic<bool> g_enabled{true};
std::atomic<int32_t> g_touchDeviceId{-1};
std::atomic<int32_t> g_autoTouchDeviceId{-1};
std::atomic<bool> g_manualOverride{false};
std::atomic<uint64_t> g_eventsSeen{0};
std::atomic<uint64_t> g_eventsRewritten{0};

int g_deviceIdReg = -1;
int g_sourceReg = -1;
int g_policyFlagsReg = -1;

std::mutex g_metaMu;
std::string g_touchDeviceName;
std::string g_autoTouchDeviceName;
std::string g_symbolName;
std::string g_lastError;

bool startsWith(const char* s, const char* prefix) {
    return std::strncmp(s, prefix, std::strlen(prefix)) == 0;
}

// Determine the ARM64 argument registers for (deviceId, source, policyFlags)
// directly from the Itanium C++ mangled parameter list of MotionEntry::MotionEntry.
bool parseMotionEntryRegs(const char* symName, int& deviceIdReg, int& sourceReg, int& policyFlagsReg) {
    const char* params = nullptr;
    if (startsWith(symName, "_ZN7android15inputdispatcher11MotionEntryC1E")) {
        params = symName + std::strlen("_ZN7android15inputdispatcher11MotionEntryC1E");
    } else if (startsWith(symName, "_ZN7android15inputdispatcher11MotionEntryC2E")) {
        params = symName + std::strlen("_ZN7android15inputdispatcher11MotionEntryC2E");
    } else if (startsWith(symName, "_ZN7android11MotionEntryC1E")) {
        params = symName + std::strlen("_ZN7android11MotionEntryC1E");
    } else if (startsWith(symName, "_ZN7android11MotionEntryC2E")) {
        params = symName + std::strlen("_ZN7android11MotionEntryC2E");
    } else {
        return false;
    }

    // Android 14+: (int32_t id, std::shared_ptr<InjectionState> injectionState,
    //               nsecs_t eventTime, int32_t deviceId, uint32_t source,
    //               [int32_t | ui::LogicalDisplayId] displayId, uint32_t policyFlags, ...)
    constexpr const char* kWithInjectionState =
        "iNSt3__110shared_ptrINS0_14InjectionStateEEElij";
    if (startsWith(params, kWithInjectionState)) {
        const char* afterSource = params + std::strlen(kWithInjectionState);
        // Verify displayId (i or ui::LogicalDisplayId) followed by uint32_t policyFlags (j)
        if (startsWith(afterSource, "ij") ||
            startsWith(afterSource, "NS_2ui16LogicalDisplayIdEj")) {
            deviceIdReg = 4;
            sourceReg = 5;
            policyFlagsReg = 7;
            return true;
        }
    }

    // Android 10..13: (int32_t id, nsecs_t eventTime, int32_t deviceId,
    //                  uint32_t source, int32_t displayId, uint32_t policyFlags, ...)
    if (startsWith(params, "ilijij") ||
        startsWith(params, "ilijNS_2ui16LogicalDisplayIdEj")) {
        deviceIdReg = 3;
        sourceReg = 4;
        policyFlagsReg = 6;
        return true;
    }

    return false;
}

bool findMotionEntryCtor(void* lib, MotionEntryAbi& out) {
    xdl_info_t info{};
    if (xdl_info(lib, XDL_DI_DLINFO, &info) != 0 || info.dlpi_phdr == nullptr) {
        return false;
    }

    const uintptr_t loadBias = reinterpret_cast<uintptr_t>(info.dli_fbase);
    const ElfW(Dyn)* dynamic = nullptr;
    for (size_t i = 0; i < info.dlpi_phnum; ++i) {
        const ElfW(Phdr)& ph = info.dlpi_phdr[i];
        if (ph.p_type == PT_DYNAMIC) {
            dynamic = reinterpret_cast<const ElfW(Dyn)*>(loadBias + ph.p_vaddr);
            break;
        }
    }
    if (!dynamic) return false;

    const ElfW(Sym)* dynsym = nullptr;
    const char* dynstr = nullptr;
    size_t dynstrSz = 0;
    const uint32_t* sysvHash = nullptr;
    const uint32_t* gnuHash = nullptr;

    for (const ElfW(Dyn)* e = dynamic; e->d_tag != DT_NULL; ++e) {
        switch (e->d_tag) {
            case DT_SYMTAB:
                dynsym = reinterpret_cast<const ElfW(Sym)*>(loadBias + e->d_un.d_ptr);
                break;
            case DT_STRTAB:
                dynstr = reinterpret_cast<const char*>(loadBias + e->d_un.d_ptr);
                break;
            case DT_STRSZ:
                dynstrSz = static_cast<size_t>(e->d_un.d_val);
                break;
            case DT_HASH:
                sysvHash = reinterpret_cast<const uint32_t*>(loadBias + e->d_un.d_ptr);
                break;
            case DT_GNU_HASH:
                gnuHash = reinterpret_cast<const uint32_t*>(loadBias + e->d_un.d_ptr);
                break;
            default:
                break;
        }
    }
    if (!dynsym || !dynstr || dynstrSz == 0) return false;

    auto tryCandidate = [&](const ElfW(Sym)& sym, bool& foundC1, MotionEntryAbi& best) {
        if (sym.st_shndx == SHN_UNDEF || sym.st_value == 0) return;
        if (ELF64_ST_TYPE(sym.st_info) != STT_FUNC) return;
        if (sym.st_name >= dynstrSz) return;
        const char* name = dynstr + sym.st_name;
        if (!std::strstr(name, "MotionEntryC")) return;

        int devReg = -1, srcReg = -1, polReg = -1;
        if (!parseMotionEntryRegs(name, devReg, srcReg, polReg)) {
            SEMU_LOGW("Skipping unrecognized MotionEntry ctor signature: %s", name);
            return;
        }

        const bool isC1 = std::strstr(name, "MotionEntryC1E") != nullptr;
        if (best.addr == nullptr || (isC1 && !foundC1)) {
            best.addr = reinterpret_cast<void*>(loadBias + sym.st_value);
            best.symbolName = name;
            best.deviceIdReg = devReg;
            best.sourceReg = srcReg;
            best.policyFlagsReg = polReg;
            if (isC1) foundC1 = true;
        }
    };

    bool foundC1 = false;
    MotionEntryAbi best;

    if (gnuHash != nullptr) {
        const uint32_t nbuckets = gnuHash[0];
        const uint32_t symoffset = gnuHash[1];
        const uint32_t bloomSize = gnuHash[2];
        const ElfW(Addr)* bloom = reinterpret_cast<const ElfW(Addr)*>(
            reinterpret_cast<const uint8_t*>(gnuHash) + 16);
        const uint32_t* buckets = reinterpret_cast<const uint32_t*>(bloom + bloomSize);
        const uint32_t* chains = buckets + nbuckets;

        for (uint32_t b = 0; b < nbuckets; ++b) {
            uint32_t idx = buckets[b];
            if (idx < symoffset) continue;
            while (true) {
                tryCandidate(dynsym[idx], foundC1, best);
                if ((chains[idx - symoffset] & 1u) != 0) break;
                ++idx;
            }
        }
    } else if (sysvHash != nullptr) {
        const uint32_t nchain = sysvHash[1];
        for (uint32_t i = 0; i < nchain; ++i) {
            tryCandidate(dynsym[i], foundC1, best);
        }
    }

    if (best.addr != nullptr) {
        out = std::move(best);
        return true;
    }
    return false;
}

void onMotionEntryCtor(shadowhook_cpu_context_t* ctx, void*) {
#if defined(__aarch64__)
    if (ctx == nullptr) return;

    const int32_t deviceId = static_cast<int32_t>(ctx->regs[g_deviceIdReg]);
    const uint32_t source = static_cast<uint32_t>(ctx->regs[g_sourceReg]);
    const uint32_t policyFlags = static_cast<uint32_t>(ctx->regs[g_policyFlagsReg]);

    const bool isTouchscreen = (source & kSourceTouchscreen) == kSourceTouchscreen;
    const bool isInjected = (policyFlags & kPolicyFlagInjected) != 0;

    // Passively learn the live physical touchscreen deviceId from real hardware touches
    // as a fallback before Java InputManager sync completes.
    if (!isInjected) {
        if (isTouchscreen && deviceId > 0) {
            if (g_autoTouchDeviceId.load(std::memory_order_relaxed) <= 0) {
                g_autoTouchDeviceId.store(deviceId, std::memory_order_release);
                if (!g_manualOverride.load(std::memory_order_acquire) &&
                    g_touchDeviceId.load(std::memory_order_relaxed) <= 0) {
                    g_touchDeviceId.store(deviceId, std::memory_order_release);
                }
            }
        }
        return;
    }

    g_eventsSeen.fetch_add(1, std::memory_order_relaxed);

    if (!g_enabled.load(std::memory_order_relaxed)) {
        return;
    }

    // Rewrite injected touch events whose deviceId was forced to
    // RESERVED_VIRTUAL_INPUT_DEVICE_ID (-1) or unset (0). Preserve explicit
    // positive physical deviceIds (e.g. filtered real touches) and non-touch
    // pointer devices (e.g. mouse / touchpad / stylus-only).
    const bool isTouchEvent = isTouchscreen || (source == 0u);
    if (!isTouchEvent || deviceId > 0) {
        return;
    }

    const int32_t targetId = g_touchDeviceId.load(std::memory_order_acquire);
    if (targetId <= 0) {
        return;
    }

    ctx->regs[g_deviceIdReg] = static_cast<uint64_t>(static_cast<uint32_t>(targetId));
    g_eventsRewritten.fetch_add(1, std::memory_order_relaxed);
#else
    (void)ctx;
#endif
}

} // namespace

bool installInputHooks() {
    if (g_hooked.load(std::memory_order_acquire)) {
        return true;
    }

#if !defined(__aarch64__)
    {
        std::lock_guard<std::mutex> lk(g_metaMu);
        g_lastError = "input hook only implemented for arm64-v8a";
    }
    return false;
#else
    // Ensure ShadowHook is initialized (idempotent if sensor_hook already initialized it).
    if (shadowhook_init(SHADOWHOOK_MODE_UNIQUE, false) != 0) {
        int err = shadowhook_get_errno();
        std::lock_guard<std::mutex> lk(g_metaMu);
        g_lastError = std::string("shadowhook_init failed: ") + shadowhook_to_errmsg(err);
        SEMU_LOGE("InputHook: %s", g_lastError.c_str());
        return false;
    }

    void* lib = xdl_open(kInputFlingerLib, XDL_DEFAULT);
    if (lib == nullptr) {
        std::lock_guard<std::mutex> lk(g_metaMu);
        g_lastError = "xdl_open(libinputflinger.so) failed";
        SEMU_LOGW("InputHook: %s", g_lastError.c_str());
        return false;
    }

    MotionEntryAbi abi;
    bool found = findMotionEntryCtor(lib, abi);
    xdl_close(lib);

    if (!found || abi.addr == nullptr) {
        std::lock_guard<std::mutex> lk(g_metaMu);
        g_lastError = "MotionEntry::MotionEntry symbol not found in libinputflinger.so";
        SEMU_LOGW("InputHook: %s", g_lastError.c_str());
        return false;
    }

    g_deviceIdReg = abi.deviceIdReg;
    g_sourceReg = abi.sourceReg;
    g_policyFlagsReg = abi.policyFlagsReg;

    // Preserve all FPSIMD registers (q0-q31) because MotionEntry::MotionEntry
    // receives float precision/cursor arguments in s0..s3.
    void* stub = shadowhook_intercept_func_addr(
        abi.addr,
        onMotionEntryCtor,
        nullptr,
        SHADOWHOOK_INTERCEPT_WITH_FPSIMD_READ_WRITE);

    if (stub == nullptr) {
        int err = shadowhook_get_errno();
        std::lock_guard<std::mutex> lk(g_metaMu);
        g_lastError = std::string("intercept MotionEntry::MotionEntry failed: ") +
                      shadowhook_to_errmsg(err);
        SEMU_LOGE("InputHook: %s", g_lastError.c_str());
        return false;
    }

    {
        std::lock_guard<std::mutex> lk(g_metaMu);
        g_symbolName = abi.symbolName;
        g_lastError.clear();
    }
    g_hooked.store(true, std::memory_order_release);
    SEMU_LOGI("Hooked %s at %p (regs: dev=w%d src=w%d policy=w%d)",
              abi.symbolName.c_str(), abi.addr,
              g_deviceIdReg, g_sourceReg, g_policyFlagsReg);
    return true;
#endif
}

void setTouchDevice(int32_t deviceId, const std::string& name, bool manualOverride) {
    if (deviceId <= 0) return;

    std::lock_guard<std::mutex> lk(g_metaMu);
    if (manualOverride) {
        g_manualOverride.store(true, std::memory_order_release);
        g_touchDeviceId.store(deviceId, std::memory_order_release);
        g_touchDeviceName = name.empty() ? "manual" : name;
        SEMU_LOGI("InputHook: manual touchscreen deviceId=%d (%s)",
                  deviceId, g_touchDeviceName.c_str());
        return;
    }

    g_autoTouchDeviceId.store(deviceId, std::memory_order_release);
    g_autoTouchDeviceName = name;
    if (!g_manualOverride.load(std::memory_order_acquire)) {
        g_touchDeviceId.store(deviceId, std::memory_order_release);
        g_touchDeviceName = name;
        SEMU_LOGI("InputHook: synced touchscreen deviceId=%d (%s)",
                  deviceId, name.c_str());
    }
}

void clearManualTouchDevice() {
    std::lock_guard<std::mutex> lk(g_metaMu);
    g_manualOverride.store(false, std::memory_order_release);
    int32_t autoId = g_autoTouchDeviceId.load(std::memory_order_acquire);
    g_touchDeviceId.store(autoId, std::memory_order_release);
    g_touchDeviceName = g_autoTouchDeviceName;
    SEMU_LOGI("InputHook: cleared manual override, restored auto deviceId=%d (%s)",
              autoId, g_touchDeviceName.c_str());
}

void setInputSpoofEnabled(bool enabled) {
    g_enabled.store(enabled, std::memory_order_release);
}

bool isInputSpoofEnabled() {
    return g_enabled.load(std::memory_order_acquire);
}

InputHookStats getInputHookStats() {
    InputHookStats s;
    s.hooked = g_hooked.load(std::memory_order_acquire);
    s.enabled = g_enabled.load(std::memory_order_acquire);
    s.touchDeviceId = g_touchDeviceId.load(std::memory_order_acquire);
    s.manualOverride = g_manualOverride.load(std::memory_order_acquire);
    s.eventsSeen = g_eventsSeen.load(std::memory_order_relaxed);
    s.eventsRewritten = g_eventsRewritten.load(std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(g_metaMu);
        s.touchDeviceName = g_touchDeviceName;
        s.symbolName = g_symbolName;
        s.lastError = g_lastError;
    }
    return s;
}

} // namespace sensemu
