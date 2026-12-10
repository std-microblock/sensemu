#pragma once

#include <android/log.h>

#define SEMU_TAG "sensemu"
#define SEMU_LOGI(...) __android_log_print(ANDROID_LOG_INFO, SEMU_TAG, __VA_ARGS__)
#define SEMU_LOGW(...) __android_log_print(ANDROID_LOG_WARN, SEMU_TAG, __VA_ARGS__)
#define SEMU_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, SEMU_TAG, __VA_ARGS__)
