#include <android/looper.h>
#include <android/sensor.h>
#include <jni.h>

#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>

namespace {

constexpr int32_t kTypes[] = {
    1,  // ACCELEROMETER
    2,  // MAGNETIC_FIELD
    4,  // GYROSCOPE
    5,  // LIGHT
    9,  // GRAVITY
    10, // LINEAR_ACCELERATION
    11, // ROTATION_VECTOR
    14, // MAGNETIC_FIELD_UNCALIBRATED
    16, // GYROSCOPE_UNCALIBRATED
    35, // ACCELEROMETER_UNCALIBRATED
};

struct NativeSample {
    int32_t type = 0;
    int64_t timestampNs = 0;
    float data[6] = {};
    uint64_t count = 0;
};

std::mutex g_mu;
NativeSample g_samples[40];
std::atomic<bool> g_running{false};
std::thread g_thread;

void samplerLoop() {
    ALooper* looper = ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
    ASensorManager* mgr = ASensorManager_getInstanceForPackage("dev.sensemu");
    if (!mgr) {
        g_running.store(false);
        return;
    }
    ASensorEventQueue* queue = ASensorManager_createEventQueue(mgr, looper, 1, nullptr, nullptr);
    if (!queue) {
        g_running.store(false);
        return;
    }

    for (int32_t t : kTypes) {
        const ASensor* s = ASensorManager_getDefaultSensor(mgr, t);
        if (s) {
            ASensorEventQueue_enableSensor(queue, s);
            int minDelay = ASensor_getMinDelay(s);
            if (minDelay > 0) {
                ASensorEventQueue_setEventRate(queue, s, std::max(minDelay, 20000));
            }
        }
    }

    ASensorEvent buf[32];
    while (g_running.load(std::memory_order_acquire)) {
        ALooper_pollOnce(100, nullptr, nullptr, nullptr);
        ssize_t n = 0;
        while ((n = ASensorEventQueue_getEvents(queue, buf, 32)) > 0) {
            std::lock_guard<std::mutex> lk(g_mu);
            for (ssize_t i = 0; i < n; ++i) {
                int32_t t = buf[i].type;
                if (t >= 0 && t < 40) {
                    auto& dst = g_samples[t];
                    dst.type = t;
                    dst.timestampNs = buf[i].timestamp;
                    for (int k = 0; k < 6; ++k) dst.data[k] = buf[i].data[k];
                    dst.count += 1;
                }
            }
        }
    }

    for (int32_t t : kTypes) {
        const ASensor* s = ASensorManager_getDefaultSensor(mgr, t);
        if (s) ASensorEventQueue_disableSensor(queue, s);
    }
    ASensorManager_destroyEventQueue(mgr, queue);
}

} // namespace

extern "C" JNIEXPORT void JNICALL
Java_dev_sensemu_app_NativeVerifier_nativeStart(JNIEnv*, jclass) {
    if (g_running.exchange(true)) return;
    g_thread = std::thread(samplerLoop);
}

extern "C" JNIEXPORT void JNICALL
Java_dev_sensemu_app_NativeVerifier_nativeStop(JNIEnv*, jclass) {
    if (!g_running.exchange(false)) return;
    if (g_thread.joinable()) g_thread.join();
}

extern "C" JNIEXPORT jstring JNICALL
Java_dev_sensemu_app_NativeVerifier_nativeSnapshotJson(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lk(g_mu);
    std::ostringstream oss;
    oss << "{";
    bool first = true;
    for (int32_t t : kTypes) {
        const auto& s = g_samples[t];
        if (!first) oss << ",";
        first = false;
        oss << "\"" << t << "\":{\"count\":" << s.count
            << ",\"ts\":" << s.timestampNs
            << ",\"v\":[" << s.data[0] << "," << s.data[1] << "," << s.data[2]
            << "," << s.data[3] << "," << s.data[4] << "," << s.data[5] << "]}";
    }
    oss << "}";
    return env->NewStringUTF(oss.str().c_str());
}
