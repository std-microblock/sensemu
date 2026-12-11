#include "control/control_server.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "common/log.h"
#include "hook/sensor_hook.h"
#include "ml/touchip_stream.h"
#include "physics/physics_engine.h"

namespace sensemu {

namespace {

std::atomic<bool> g_running{false};
std::atomic<uint16_t> g_port{17920};
std::mutex g_errMu;
std::string g_err;

std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) >= 0x20) out += c;
                break;
        }
    }
    return out;
}

// Lightweight JSON extractors (zero external dependencies)
bool extractJsonString(const std::string& body, const std::string& key, std::string& out) {
    std::string needle = "\"" + key + "\"";
    size_t pos = body.find(needle);
    if (pos == std::string::npos) return false;
    pos = body.find(':', pos + needle.size());
    if (pos == std::string::npos) return false;
    pos = body.find('"', pos + 1);
    if (pos == std::string::npos) return false;
    size_t end = body.find('"', pos + 1);
    if (end == std::string::npos) return false;
    out = body.substr(pos + 1, end - pos - 1);
    return true;
}

bool extractJsonNumber(const std::string& body, const std::string& key, double& out) {
    std::string needle = "\"" + key + "\"";
    size_t pos = body.find(needle);
    if (pos == std::string::npos) return false;
    pos = body.find(':', pos + needle.size());
    if (pos == std::string::npos) return false;
    ++pos;
    while (pos < body.size() && (body[pos] == ' ' || body[pos] == '\t')) ++pos;
    if (pos >= body.size()) return false;
    char* endPtr = nullptr;
    double val = std::strtod(body.c_str() + pos, &endPtr);
    if (endPtr == body.c_str() + pos) return false;
    out = val;
    return true;
}

bool extractJsonFloatArray(const std::string& body, const std::string& key, std::vector<float>& out) {
    std::string needle = "\"" + key + "\"";
    size_t pos = body.find(needle);
    if (pos == std::string::npos) return false;
    pos = body.find('[', pos + needle.size());
    if (pos == std::string::npos) return false;
    size_t end = body.find(']', pos + 1);
    if (end == std::string::npos) return false;
    std::string slice = body.substr(pos + 1, end - pos - 1);
    const char* p = slice.c_str();
    out.clear();
    while (*p) {
        while (*p == ' ' || *p == ',' || *p == '\t' || *p == '\n') ++p;
        if (!*p) break;
        char* next = nullptr;
        float v = std::strtof(p, &next);
        if (next == p) break;
        out.push_back(v);
        p = next;
    }
    return !out.empty();
}

std::string buildSensorsJson() {
    auto list = listHardwareSensors();
    std::ostringstream oss;
    oss << "{\"ok\":true,\"count\":" << list.size() << ",\"sensors\":[";
    for (size_t i = 0; i < list.size(); ++i) {
        if (i > 0) oss << ",";
        const auto& s = list[i];
        oss << "{\"handle\":" << s.handle
            << ",\"type\":" << s.type
            << ",\"resolution\":" << s.resolution
            << ",\"maxRange\":" << s.maxRange
            << ",\"reportingMode\":" << s.reportingMode
            << ",\"name\":\"" << jsonEscape(s.name) << "\""
            << ",\"vendor\":\"" << jsonEscape(s.vendor) << "\"}";
    }
    oss << "]}";
    return oss.str();
}

std::string handleRequest(const std::string& method, const std::string& path, const std::string& body) {
    auto& engine = PhysicsEngine::instance();

    if (method == "GET" && (path == "/health" || path == "/status" || path == "/")) {
        return buildStatusJson();
    }
    if (method == "GET" && path == "/sensors") {
        return buildSensorsJson();
    }
    if (method == "POST" && path == "/enable") {
        std::string presetStr;
        Preset p = Preset::HandheldBrowse;
        if (extractJsonString(body, "preset", presetStr)) {
            PhysicsEngine::parsePreset(presetStr, p);
        }
        if (p == Preset::Passthrough) p = Preset::HandheldBrowse;
        engine.setPreset(p);
        return buildStatusJson();
    }
    if (method == "POST" && path == "/disable") {
        engine.setPreset(Preset::Passthrough);
        return buildStatusJson();
    }
    if (method == "POST" && path == "/preset") {
        std::string presetStr;
        Preset p = Preset::HandheldBrowse;
        if (!extractJsonString(body, "preset", presetStr) || !PhysicsEngine::parsePreset(presetStr, p)) {
            return "{\"ok\":false,\"error\":\"invalid preset\"}";
        }
        engine.setPreset(p);
        return buildStatusJson();
    }
    if (method == "POST" && path == "/pose") {
        PoseConfig pose = engine.getPose();
        double v = 0;
        if (extractJsonNumber(body, "pitchDeg", v)) pose.pitchDeg = static_cast<float>(v);
        if (extractJsonNumber(body, "rollDeg", v)) pose.rollDeg = static_cast<float>(v);
        if (extractJsonNumber(body, "yawDeg", v)) pose.yawDeg = static_cast<float>(v);
        if (extractJsonNumber(body, "lux", v)) pose.lux = static_cast<float>(v);
        if (extractJsonNumber(body, "proximity", v)) pose.proximity = static_cast<float>(v);
        if (extractJsonNumber(body, "pressure", v)) pose.pressure = static_cast<float>(v);
        if (extractJsonNumber(body, "deviceOrientation", v)) pose.deviceOrientation = static_cast<int>(v);
        engine.setPose(pose);
        return buildStatusJson();
    }
    if (method == "POST" && path == "/impulse") {
        std::string kindStr = "tap";
        extractJsonString(body, "type", kindStr);
        double nx = 0.5, ny = 0.5, nx2 = 0.5, ny2 = 0.5, intensity = 1.0, durationMs = 60.0;
        extractJsonNumber(body, "nx", nx);
        extractJsonNumber(body, "ny", ny);
        extractJsonNumber(body, "nx2", nx2);
        extractJsonNumber(body, "ny2", ny2);
        extractJsonNumber(body, "intensity", intensity);
        extractJsonNumber(body, "durationMs", durationMs);

        if (kindStr == "shake") {
            engine.triggerShake(static_cast<int>(durationMs > 100 ? durationMs : 1200),
                                static_cast<float>(intensity));
        } else {
            int kind = (kindStr == "swipe") ? 1 : 0;
            engine.addImpulse(kind, static_cast<float>(nx), static_cast<float>(ny),
                              static_cast<float>(nx2), static_cast<float>(ny2),
                              static_cast<float>(intensity), static_cast<int>(durationMs));
        }
        return "{\"ok\":true}";
    }
    if (method == "POST" && path == "/config") {
        std::string stepMode, dcPolicy;
        if (extractJsonString(body, "stepMode", stepMode)) {
            engine.setStepMode(stepMode == "override" ? StepMode::Override : StepMode::Passthrough);
        }
        if (extractJsonString(body, "directChannelPolicy", dcPolicy)) {
            engine.setDirectChannelPolicy(dcPolicy == "block" ? DirectChannelPolicy::Block
                                                              : DirectChannelPolicy::Monitor);
        }
        double noiseScale = 1.0;
        if (extractJsonNumber(body, "noiseScale", noiseScale)) {
            engine.setNoiseScale(static_cast<float>(noiseScale));
        }
        return buildStatusJson();
    }
    if (method == "POST" && path == "/override") {
        double typeVal = 0, durationMs = 0;
        std::vector<float> vals;
        if (!extractJsonNumber(body, "type", typeVal)) {
            return "{\"ok\":false,\"error\":\"missing type\"}";
        }
        extractJsonNumber(body, "durationMs", durationMs);
        if (extractJsonFloatArray(body, "values", vals)) {
            engine.setOverride(static_cast<int32_t>(typeVal), vals.data(),
                               static_cast<int>(vals.size()), static_cast<int>(durationMs));
        } else {
            engine.clearOverride(static_cast<int32_t>(typeVal));
        }
        return "{\"ok\":true}";
    }
    if (method == "POST" && path == "/override/clear") {
        engine.clearAllOverrides();
        return "{\"ok\":true}";
    }
    if (method == "POST" && path == "/ml/upload") {
        auto& ml = TouchipStream::instance();
        bool ok = ml.loadFromBytes(
            reinterpret_cast<const uint8_t*>(body.data()),
            body.size(),
            true
        );
        if (!ok) {
            return "{\"ok\":false,\"error\":\"invalid TIPW bundle\"}";
        }
        return buildStatusJson();
    }
    if (method == "POST" && path == "/ml") {
        auto& ml = TouchipStream::instance();
        std::string modelPath;
        if (extractJsonString(body, "path", modelPath) && !modelPath.empty()) {
            ml.reload(modelPath);
        } else if (body.find("\"reload\"") != std::string::npos) {
            ml.reload("");
        }
        if (body.find("\"enabled\":false") != std::string::npos ||
            body.find("\"enabled\": false") != std::string::npos) {
            ml.setEnabled(false);
        } else if (body.find("\"enabled\":true") != std::string::npos ||
                   body.find("\"enabled\": true") != std::string::npos) {
            ml.setEnabled(true);
        }
        return buildStatusJson();
    }

    return "{\"ok\":false,\"error\":\"not found\"}";
}

void serveClient(int clientFd) {
    struct timeval tv {};
    tv.tv_sec = 2;
    tv.tv_usec = 0;
    setsockopt(clientFd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(clientFd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    std::string req;
    char buf[8192];
    size_t contentLength = 0;
    size_t headerEnd = std::string::npos;
    size_t maxReqSize = 65536;

    while (req.size() < maxReqSize) {
        ssize_t n = recv(clientFd, buf, sizeof(buf), 0);
        if (n <= 0) break;
        req.append(buf, static_cast<size_t>(n));
        if (headerEnd == std::string::npos) {
            headerEnd = req.find("\r\n\r\n");
            if (headerEnd != std::string::npos) {
                std::string headers = req.substr(0, headerEnd);
                if (headers.find("POST /ml/upload ") == 0) {
                    maxReqSize = 16 * 1024 * 1024;
                }
                // Case-insensitive search for Content-Length
                for (size_t i = 0; i < headers.size(); ++i) {
                    if (strncasecmp(headers.c_str() + i, "content-length:", 15) == 0) {
                        contentLength = static_cast<size_t>(std::strtoul(headers.c_str() + i + 15, nullptr, 10));
                        break;
                    }
                }
                if (headerEnd + 4 + contentLength <= maxReqSize) {
                    req.reserve(headerEnd + 4 + contentLength);
                }
            }
        }
        if (headerEnd != std::string::npos && req.size() >= headerEnd + 4 + contentLength) {
            break;
        }
    }

    if (headerEnd != std::string::npos) {
        size_t lineEnd = req.find("\r\n");
        std::string firstLine = req.substr(0, lineEnd);
        std::string method, path;
        std::istringstream iss(firstLine);
        iss >> method >> path;
        size_t qpos = path.find('?');
        if (qpos != std::string::npos) path = path.substr(0, qpos);

        std::string body = req.substr(headerEnd + 4, contentLength);
        std::string respBody = handleRequest(method, path, body);

        std::ostringstream resp;
        resp << "HTTP/1.1 200 OK\r\n"
             << "Content-Type: application/json\r\n"
             << "Connection: close\r\n"
             << "Content-Length: " << respBody.size() << "\r\n\r\n"
             << respBody;
        std::string wire = resp.str();
        send(clientFd, wire.data(), wire.size(), MSG_NOSIGNAL);
    }

    close(clientFd);
}

void serverLoop(int serverFd) {
    while (g_running.load(std::memory_order_acquire)) {
        struct sockaddr_in cli {};
        socklen_t cliLen = sizeof(cli);
        int fd = accept(serverFd, reinterpret_cast<struct sockaddr*>(&cli), &cliLen);
        if (fd < 0) {
            if (errno == EINTR) continue;
            break;
        }
        serveClient(fd);
    }
    close(serverFd);
    g_running.store(false, std::memory_order_release);
}

} // namespace

std::string buildStatusJson() {
    auto stats = getHookStats();
    auto snap = PhysicsEngine::instance().snapshot(PhysicsEngine::nowBoottimeNs());
    auto dcList = listDirectChannelRecords();

    auto ml = TouchipStream::instance().status();
    std::ostringstream oss;
    oss << "{\"ok\":true"
        << ",\"version\":\"0.1.0\""
        << ",\"active\":" << (snap.preset != Preset::Passthrough ? "true" : "false")
        << ",\"preset\":\"" << PhysicsEngine::presetName(snap.preset) << "\""
        << ",\"ml\":{\"enabled\":" << (ml.enabled ? "true" : "false")
        << ",\"loaded\":" << (ml.loaded ? "true" : "false")
        << ",\"active\":" << (ml.active ? "true" : "false")
        << ",\"chunksGenerated\":" << ml.chunksGenerated
        << ",\"touchEventsSeen\":" << ml.touchEventsSeen
        << ",\"modelPath\":\"" << jsonEscape(ml.modelPath) << "\""
        << ",\"lastError\":\"" << jsonEscape(ml.lastError) << "\"}"
        << ",\"stepMode\":\"" << (snap.stepMode == StepMode::Override ? "override" : "passthrough") << "\""
        << ",\"directChannelPolicy\":\"" << (snap.directChannelPolicy == DirectChannelPolicy::Block ? "block" : "monitor") << "\""
        << ",\"noiseScale\":" << snap.noiseScale
        << ",\"server\":{\"running\":" << (g_running.load() ? "true" : "false")
        << ",\"port\":" << g_port.load() << "}"
        << ",\"hook\":{\"sendEvents\":" << (stats.sendEventsHooked ? "true" : "false")
        << ",\"directChannel\":" << (stats.directConnHooked ? "true" : "false")
        << ",\"registeredSensors\":" << stats.registeredSensors
        << ",\"eventsSeen\":" << stats.totalEventsSeen
        << ",\"eventsRewritten\":" << stats.totalEventsRewritten
        << ",\"eventsInjected\":" << stats.totalEventsInjected
        << ",\"directChannelHits\":" << stats.directChannelHits
        << ",\"lastError\":\"" << jsonEscape(stats.lastError) << "\"}"
        << ",\"state\":{\"timestampNs\":" << snap.timestampNs
        << ",\"acc\":[" << snap.acc.x << "," << snap.acc.y << "," << snap.acc.z << "]"
        << ",\"gravity\":[" << snap.gravity.x << "," << snap.gravity.y << "," << snap.gravity.z << "]"
        << ",\"linearAcc\":[" << snap.linearAcc.x << "," << snap.linearAcc.y << "," << snap.linearAcc.z << "]"
        << ",\"gyro\":[" << snap.gyro.x << "," << snap.gyro.y << "," << snap.gyro.z << "]"
        << ",\"mag\":[" << snap.mag.x << "," << snap.mag.y << "," << snap.mag.z << "]"
        << ",\"quat\":[" << snap.q.x << "," << snap.q.y << "," << snap.q.z << "," << snap.q.w << "]"
        << ",\"orientationDeg\":[" << snap.orientationDeg.x << "," << snap.orientationDeg.y << "," << snap.orientationDeg.z << "]"
        << ",\"lux\":" << snap.lux
        << ",\"proximity\":" << snap.proximity
        << ",\"pressure\":" << snap.pressure
        << ",\"stepCount\":" << snap.stepCount << "}"
        << ",\"directChannels\":[";
    for (size_t i = 0; i < dcList.size(); ++i) {
        if (i > 0) oss << ",";
        oss << "{\"timestampNs\":" << dcList[i].timestampNs
            << ",\"size\":" << dcList[i].size
            << ",\"type\":" << dcList[i].channelType
            << ",\"blocked\":" << (dcList[i].blocked ? "true" : "false") << "}";
    }
    oss << "]}";
    return oss.str();
}

bool startControlServer(uint16_t port) {
    if (g_running.load(std::memory_order_acquire)) {
        return true;
    }

    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        std::lock_guard<std::mutex> lk(g_errMu);
        g_err = std::string("socket() failed: ") + std::strerror(errno);
        SEMU_LOGE("%s", g_err.c_str());
        return false;
    }

    int opt = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);

    if (bind(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        std::lock_guard<std::mutex> lk(g_errMu);
        g_err = std::string("bind(127.0.0.1:") + std::to_string(port) + ") failed: " + std::strerror(errno);
        SEMU_LOGE("%s", g_err.c_str());
        close(fd);
        return false;
    }

    if (listen(fd, 16) != 0) {
        std::lock_guard<std::mutex> lk(g_errMu);
        g_err = std::string("listen() failed: ") + std::strerror(errno);
        SEMU_LOGE("%s", g_err.c_str());
        close(fd);
        return false;
    }

    g_port.store(port, std::memory_order_release);
    g_running.store(true, std::memory_order_release);
    std::thread(serverLoop, fd).detach();
    SEMU_LOGI("Control HTTP server listening on 127.0.0.1:%u", static_cast<unsigned>(port));
    return true;
}

bool isControlServerRunning() {
    return g_running.load(std::memory_order_acquire);
}

uint16_t getControlServerPort() {
    return g_port.load(std::memory_order_acquire);
}

std::string getControlServerError() {
    std::lock_guard<std::mutex> lk(g_errMu);
    return g_err;
}

} // namespace sensemu
