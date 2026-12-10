#pragma once

#include <cstdint>
#include <string>

namespace sensemu {

bool startControlServer(uint16_t port = 17920);
bool isControlServerRunning();
uint16_t getControlServerPort();
std::string getControlServerError();
std::string buildStatusJson();

} // namespace sensemu
