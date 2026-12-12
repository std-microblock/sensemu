#pragma once

#include <cstdint>
#include <string>

namespace sensemu {

struct InputHookStats {
    bool hooked = false;
    bool enabled = true;
    int32_t touchDeviceId = -1;
    std::string touchDeviceName;
    bool manualOverride = false;
    std::string symbolName;
    uint64_t eventsSeen = 0;
    uint64_t eventsRewritten = 0;
    std::string lastError;
};

// Install ShadowHook interceptor on InputDispatcher's MotionEntry constructor in
// libinputflinger.so so injected touchscreen events (deviceId == -1 / 0) carry
// the real physical touchscreen deviceId instead of RESERVED_VIRTUAL_INPUT_DEVICE_ID.
bool installInputHooks();

// Register the discovered physical touchscreen device (or manual override).
void setTouchDevice(int32_t deviceId, const std::string& name, bool manualOverride = false);

// Clear any manual override so auto-discovered hardware touchscreen ID is used.
void clearManualTouchDevice();

// Enable or disable injected touchscreen deviceId rewriting at runtime.
void setInputSpoofEnabled(bool enabled);
bool isInputSpoofEnabled();

InputHookStats getInputHookStats();

} // namespace sensemu
