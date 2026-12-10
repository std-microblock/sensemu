export type SensemuPreset =
  | 'passthrough'
  | 'handheld_browse'
  | 'handheld_walk'
  | 'desk_touch'
  | 'shake'

export type SensemuStepMode = 'passthrough' | 'override'
export type SensemuDirectChannelPolicy = 'monitor' | 'block'

export interface SensemuClientOptions {
  /** ADB device serial. If omitted, uses the default connected device. */
  serial?: string
  /** Path to `adb` binary (default: "adb"). */
  adbPath?: string
  /** Device-side HTTP control port (default: 17920). */
  devicePort?: number
  /** Local forwarded port on host (default: same as devicePort). */
  localPort?: number
  /** Auto-run `adb forward` on first request (default: true). */
  autoForward?: boolean
  /** Request timeout in ms (default: 3000). */
  timeoutMs?: number
}

export interface SensemuPoseInput {
  pitchDeg?: number
  rollDeg?: number
  yawDeg?: number
  lux?: number
  proximity?: number
  pressure?: number
  deviceOrientation?: number
}

export interface SensemuImpulseInput {
  type: 'tap' | 'swipe' | 'shake'
  /** Normalized X coordinate [0, 1] */
  nx?: number
  /** Normalized Y coordinate [0, 1] */
  ny?: number
  /** Normalized end X for swipe [0, 1] */
  nx2?: number
  /** Normalized end Y for swipe [0, 1] */
  ny2?: number
  intensity?: number
  durationMs?: number
}

export interface SensemuConfigInput {
  stepMode?: SensemuStepMode
  directChannelPolicy?: SensemuDirectChannelPolicy
  noiseScale?: number
}

export interface SensemuOverrideInput {
  type: number
  values?: number[]
  durationMs?: number
}

export interface SensemuDirectChannelRecord {
  timestampNs: number
  size: number
  type: number
  blocked: boolean
}

export interface SensemuStatus {
  ok: boolean
  version: string
  active: boolean
  preset: SensemuPreset
  stepMode: SensemuStepMode
  directChannelPolicy: SensemuDirectChannelPolicy
  noiseScale: number
  server: {
    running: boolean
    port: number
  }
  hook: {
    sendEvents: boolean
    directChannel: boolean
    registeredSensors: number
    eventsSeen: number
    eventsRewritten: number
    eventsInjected: number
    directChannelHits: number
    lastError: string
  }
  state: {
    timestampNs: number
    acc: [number, number, number]
    gravity: [number, number, number]
    linearAcc: [number, number, number]
    gyro: [number, number, number]
    mag: [number, number, number]
    quat: [number, number, number, number]
    orientationDeg: [number, number, number]
    lux: number
    proximity: number
    pressure: number
    stepCount: number
  }
  directChannels: SensemuDirectChannelRecord[]
}

export interface SensemuHardwareSensor {
  handle: number
  type: number
  resolution: number
  maxRange: number
  reportingMode: number
  name: string
  vendor: string
}

export interface SensemuSensorsResponse {
  ok: boolean
  count: number
  sensors: SensemuHardwareSensor[]
}
