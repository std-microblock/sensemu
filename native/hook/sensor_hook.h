#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace sensemu {

struct HardwareSensorMeta {
    int32_t handle = 0;
    int32_t type = 0;
    float resolution = 0.0f;
    float maxRange = 0.0f;
    int32_t reportingMode = 0;
    std::string name;
    std::string vendor;
};

struct DirectChannelRecord {
    int64_t timestampNs = 0;
    int32_t size = 0;
    int32_t channelType = 0;
    bool blocked = false;
};

struct HookStats {
    bool sendEventsHooked = false;
    bool directConnHooked = false;
    std::string lastError;
    uint64_t totalEventsSeen = 0;
    uint64_t totalEventsRewritten = 0;
    uint64_t totalEventsInjected = 0;
    uint64_t directChannelHits = 0;
    uint64_t registeredSensors = 0;
};

bool installSensorHooks();
void registerHardwareSensor(const HardwareSensorMeta& meta);
std::vector<HardwareSensorMeta> listHardwareSensors();
std::vector<DirectChannelRecord> listDirectChannelRecords();
HookStats getHookStats();

} // namespace sensemu
