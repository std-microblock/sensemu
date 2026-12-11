<p align="center">
  <img src="assets/logo.svg" width="128" alt="sensemu" />
</p>

<h1 align="center">sensemu</h1>

<p align="center">
  <img src="https://img.shields.io/badge/license-MIT-blue?style=flat-square" alt="License" />
  <img src="https://img.shields.io/badge/android-arm64--v8a-3DDC84?style=flat-square" alt="Android arm64-v8a" />
  <img src="https://img.shields.io/badge/scope-system__server%20only-6E9BFF?style=flat-square" alt="Zero App Injection" />
</p>

物理自洽的 Android 6-DoF 全传感器模拟器（仅注入 `system_server`，对目标 App 零注入）。

[English](README.md)

<p align="center">
  <img src="assets/screen-passthrough.png" width="260" alt="原厂透传" />
  <img src="assets/screen-browse.png" width="260" alt="手持浏览" />
  <img src="assets/screen-walk.png" width="260" alt="步行模式" />
</p>

## 原理

```text
任意 App（Java SensorManager / Native ASensorManager）  <-- 零注入
        ▲
        │ BitTube
SensorService (system_server)
        ▲
        │ SensorDevice::poll() [sensemu 6-DoF 物理引擎 + DirectChannel 监控]
        │      ▲
        │      └── http://127.0.0.1:17920  <-- 自检 App / HTTP CLI / TS SDK
原厂 Sensor HAL（100% 保留真机全部硬件传感器元信息）
```

## 快速开始

```bash
# 1. 编译 arm64-v8a Native 库与 LSPosed APK
xmake f -p android -a arm64-v8a --ndk_sdkver=30 -m release -y
xmake -a
node scripts/build-apk.mjs

# 2. 流式安装（在 LSPosed 仅勾选「系统框架」后重启生效）
adb install --no-incremental -r build/sensemu.apk
```

## TypeScript SDK

SDK 仅封装 HTTP 协议，不负责 ADB 转发；在宿主机调用时请自行转发端口（如 `adb forward tcp:17920 tcp:17920`），或传入自定义 `transport`。

```ts
import { createSensemuClient } from 'sensemu'

const sensor = createSensemuClient({ baseUrl: 'http://127.0.0.1:17920' })

await sensor.enable('handheld_browse')
await sensor.setPose({ pitchDeg: 45, lux: 320 })
await sensor.setPreset('handheld_walk')
await sensor.shake(1200)

const status = await sensor.status()
console.log(status.hook.eventsRewritten, status.state.acc)

await sensor.disable() // 恢复原厂硬件透传
```

## CLI

```bash
npx sensemu status --pretty
npx sensemu enable handheld_browse
npx sensemu preset handheld_walk
npx sensemu pose --pitch 45 --lux 320
npx sensemu shake --duration 1200
npx sensemu disable
```
