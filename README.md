<p align="center">
  <img src="assets/logo.svg" width="128" alt="sensemu" />
</p>

<h1 align="center">sensemu</h1>

<p align="center">
  <img src="https://img.shields.io/badge/license-MIT-blue?style=flat-square" alt="License" />
  <img src="https://img.shields.io/badge/android-arm64--v8a-3DDC84?style=flat-square" alt="Android arm64-v8a" />
  <img src="https://img.shields.io/badge/scope-system__server%20only-6E9BFF?style=flat-square" alt="Zero App Injection" />
</p>

Physically coherent 6-DoF Android sensor emulator (`system_server` only, zero target-app injection).

[中文](README.zh-CN.md)

<p align="center">
  <img src="assets/screen-passthrough.png" width="260" alt="Passthrough" />
  <img src="assets/screen-browse.png" width="260" alt="Handheld Browse" />
  <img src="assets/screen-walk.png" width="260" alt="Handheld Walk" />
</p>

## Architecture

```text
App (Java SensorManager / Native ASensorManager)   <-- zero injection
        ▲
        │ BitTube
SensorService (system_server)
        ▲
        │ SensorDevice::poll() [sensemu 6-DoF physics + DirectChannel monitor]
        │      ▲
        │      └── http://127.0.0.1:17920  <-- App UI / ADB CLI / TS SDK
Hardware Sensor HAL (51 real hardware sensors preserved)
```

## Quick Start

```bash
# 1. Build native arm64-v8a libraries & signed LSPosed APK
xmake f -p android -a arm64-v8a --ndk_sdkver=30 -m release -y
xmake -a
node scripts/build-apk.mjs

# 2. Install APK (enable in LSPosed with scope = System Framework only, then reboot)
adb install --no-incremental -r build/sensemu.apk
```

## Usage (TypeScript SDK)

```ts
import { createSensemuClient } from 'sensemu'

const sensor = createSensemuClient({ serial: 'd17d3990' })

await sensor.enable('handheld_browse')
await sensor.impulse({ type: 'tap', nx: 0.65, ny: 0.35, intensity: 1.4, durationMs: 65 })
await sensor.setPreset('handheld_walk')
await sensor.shake(1200)

const status = await sensor.status()
console.log(status.hook.eventsRewritten, status.state.acc)

await sensor.disable() // back to hardware passthrough
```

## CLI

```bash
npx sensemu status --pretty
npx sensemu enable handheld_browse
npx sensemu preset handheld_walk
npx sensemu tap --nx 0.6 --ny 0.4 --intensity 1.3
npx sensemu shake --duration 1200
npx sensemu disable
```
