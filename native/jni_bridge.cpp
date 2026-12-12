#include <jni.h>
#include <string>

#include "common/log.h"
#include "control/control_server.h"
#include "hook/input_hook.h"
#include "hook/sensor_hook.h"
#include "ml/touchip_stream.h"
#include "physics/physics_engine.h"

namespace {

std::string jstringToStd(JNIEnv* env, jstring s) {
    if (!s) return "";
    const char* chars = env->GetStringUTFChars(s, nullptr);
    if (!chars) return "";
    std::string out(chars);
    env->ReleaseStringUTFChars(s, chars);
    return out;
}

} // namespace

extern "C" JNIEXPORT jboolean JNICALL
Java_dev_sensemu_xposed_NativeBridge_nativeInit(JNIEnv*, jclass, jint port) {
    bool hookOk = sensemu::installSensorHooks();
    bool inputOk = sensemu::installInputHooks();
    bool mlOk = sensemu::TouchipStream::instance().init();
    bool srvOk = sensemu::startControlServer(static_cast<uint16_t>(port > 0 ? port : 17920));
    SEMU_LOGI("nativeInit done: hookOk=%d inputOk=%d mlOk=%d srvOk=%d",
              hookOk ? 1 : 0, inputOk ? 1 : 0, mlOk ? 1 : 0, srvOk ? 1 : 0);
    return (hookOk && srvOk) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL
Java_dev_sensemu_xposed_NativeBridge_nativeSetTouchDevice(
    JNIEnv* env, jclass, jint deviceId, jstring name) {
    sensemu::setTouchDevice(static_cast<int32_t>(deviceId), jstringToStd(env, name), false);
}

extern "C" JNIEXPORT void JNICALL
Java_dev_sensemu_xposed_NativeBridge_nativeOnTouchEvent(
    JNIEnv*, jclass, jint action, jfloat nx, jfloat ny) {
    sensemu::TouchipStream::instance().onTouchEvent(
        static_cast<int>(action),
        static_cast<float>(nx),
        static_cast<float>(ny),
        sensemu::PhysicsEngine::nowBoottimeNs()
    );
}

extern "C" JNIEXPORT void JNICALL
Java_dev_sensemu_xposed_NativeBridge_nativeRegisterSensor(
    JNIEnv* env, jclass,
    jint handle, jint type, jfloat resolution, jfloat maxRange,
    jint reportingMode, jstring name, jstring vendor) {
    sensemu::HardwareSensorMeta meta;
    meta.handle = handle;
    meta.type = type;
    meta.resolution = resolution;
    meta.maxRange = maxRange;
    meta.reportingMode = reportingMode;
    meta.name = jstringToStd(env, name);
    meta.vendor = jstringToStd(env, vendor);
    sensemu::registerHardwareSensor(meta);
}

extern "C" JNIEXPORT jstring JNICALL
Java_dev_sensemu_xposed_NativeBridge_nativeGetStatusJson(JNIEnv* env, jclass) {
    std::string json = sensemu::buildStatusJson();
    return env->NewStringUTF(json.c_str());
}
