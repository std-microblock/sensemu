export type SensemuPreset =
  | 'passthrough'
  | 'handheld_browse'
  | 'handheld_walk'
  | 'desk_touch'
  | 'shake'

export type SensemuActivePreset = Exclude<SensemuPreset, 'passthrough'>
export type SensemuStepMode = 'passthrough' | 'override'
export type SensemuDirectChannelPolicy = 'monitor' | 'block'

export interface SensemuEnableInput {
  preset?: SensemuActivePreset
}

export interface SensemuPresetInput {
  preset: SensemuPreset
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

export interface SensemuShakeInput {
  durationMs?: number
  intensity?: number
}

export interface SensemuConfigInput {
  stepMode?: SensemuStepMode
  directChannelPolicy?: SensemuDirectChannelPolicy
  noiseScale?: number
  /** Rewrite injected touchscreen deviceId (-1) to the physical touchscreen ID (default true). */
  spoofTouchDeviceId?: boolean
  /** Override target touchscreen deviceId (> 0), or <= 0 to restore auto-detected physical touchscreen. */
  touchDeviceId?: number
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
  ok: true
  version: string
  active: boolean
  preset: SensemuPreset
  ml: {
    loaded: boolean
    active: boolean
    chunksGenerated: number
    touchEventsSeen: number
    lastError: string
  }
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
  input?: {
    hooked: boolean
    enabled: boolean
    touchDeviceId: number
    touchDeviceName: string
    manualOverride: boolean
    eventsSeen: number
    eventsRewritten: number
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
  ok: true
  count: number
  sensors: SensemuHardwareSensor[]
}

export interface SensemuOkResponse {
  ok: true
}

export interface SensemuErrorResponse {
  ok: false
  error: string
}

export type SensemuResponse<T> = T | SensemuErrorResponse
