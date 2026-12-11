import type {
  SensemuActivePreset,
  SensemuConfigInput,
  SensemuEnableInput,
  SensemuErrorResponse,
  SensemuOkResponse,
  SensemuOverrideInput,
  SensemuPoseInput,
  SensemuPreset,
  SensemuPresetInput,
  SensemuSensorsResponse,
  SensemuShakeInput,
  SensemuStatus,
} from './types.js'

export const SENSEMU_DEFAULT_PORT = 17920
export const SENSEMU_DEFAULT_BASE_URL = `http://127.0.0.1:${SENSEMU_DEFAULT_PORT}`

export const SENSEMU_ROUTES = {
  health: '/health',
  status: '/status',
  sensors: '/sensors',
  enable: '/enable',
  disable: '/disable',
  preset: '/preset',
  pose: '/pose',
  shake: '/shake',
  config: '/config',
  override: '/override',
  clearOverrides: '/override/clear',
} as const

export type SensemuHttpMethod = 'GET' | 'POST'

export interface SensemuProtocolRequest<TRes = unknown, TBody = unknown> {
  readonly method: SensemuHttpMethod
  readonly path: string
  readonly body?: TBody
  /** Phantom response type for typed transport implementations. */
  readonly _response?: TRes
}

export type SensemuTransport = <TRes, TBody = unknown>(
  req: SensemuProtocolRequest<TRes, TBody>,
) => Promise<TRes>

export interface SensemuHttpTransportOptions {
  /** Base HTTP URL of the sensemu control server (default: "http://127.0.0.1:17920"). */
  baseUrl?: string
  /** Request timeout in ms (default: 3000). */
  timeoutMs?: number
  /** Custom fetch implementation (default: globalThis.fetch). */
  fetch?: typeof globalThis.fetch
}

export class SensemuProtocolError extends Error {
  readonly method: SensemuHttpMethod
  readonly path: string
  readonly status?: number
  readonly serverError?: string

  constructor(
    message: string,
    info: {
      method: SensemuHttpMethod
      path: string
      status?: number
      serverError?: string
    },
  ) {
    super(message)
    this.name = 'SensemuProtocolError'
    this.method = info.method
    this.path = info.path
    this.status = info.status
    this.serverError = info.serverError
  }
}

function isErrorResponse(value: unknown): value is SensemuErrorResponse {
  return (
    typeof value === 'object' &&
    value !== null &&
    'ok' in value &&
    (value as { ok?: unknown }).ok === false
  )
}

export function parseSensemuResponse<T>(
  raw: unknown,
  req: Pick<SensemuProtocolRequest, 'method' | 'path'>,
): T {
  if (isErrorResponse(raw)) {
    const serverError = typeof raw.error === 'string' ? raw.error : 'unknown error'
    throw new SensemuProtocolError(
      `sensemu protocol error on ${req.method} ${req.path}: ${serverError}`,
      { method: req.method, path: req.path, serverError },
    )
  }
  return raw as T
}

export const sensemuProtocol = {
  status(): SensemuProtocolRequest<SensemuStatus> {
    return { method: 'GET', path: SENSEMU_ROUTES.status }
  },

  sensors(): SensemuProtocolRequest<SensemuSensorsResponse> {
    return { method: 'GET', path: SENSEMU_ROUTES.sensors }
  },

  enable(preset: SensemuActivePreset = 'handheld_browse'): SensemuProtocolRequest<SensemuStatus, SensemuEnableInput> {
    return { method: 'POST', path: SENSEMU_ROUTES.enable, body: { preset } }
  },

  disable(): SensemuProtocolRequest<SensemuStatus, Record<string, never>> {
    return { method: 'POST', path: SENSEMU_ROUTES.disable, body: {} }
  },

  setPreset(preset: SensemuPreset): SensemuProtocolRequest<SensemuStatus, SensemuPresetInput> {
    return { method: 'POST', path: SENSEMU_ROUTES.preset, body: { preset } }
  },

  setPose(pose: SensemuPoseInput): SensemuProtocolRequest<SensemuStatus, SensemuPoseInput> {
    return { method: 'POST', path: SENSEMU_ROUTES.pose, body: pose }
  },

  shake(input: SensemuShakeInput = {}): SensemuProtocolRequest<SensemuOkResponse, Required<SensemuShakeInput>> {
    return {
      method: 'POST',
      path: SENSEMU_ROUTES.shake,
      body: {
        durationMs: input.durationMs ?? 1200,
        intensity: input.intensity ?? 1.0,
      },
    }
  },

  config(cfg: SensemuConfigInput): SensemuProtocolRequest<SensemuStatus, SensemuConfigInput> {
    return { method: 'POST', path: SENSEMU_ROUTES.config, body: cfg }
  },

  override(input: SensemuOverrideInput): SensemuProtocolRequest<SensemuOkResponse, SensemuOverrideInput> {
    return { method: 'POST', path: SENSEMU_ROUTES.override, body: input }
  },

  clearOverrides(): SensemuProtocolRequest<SensemuOkResponse, Record<string, never>> {
    return { method: 'POST', path: SENSEMU_ROUTES.clearOverrides, body: {} }
  },
} as const

export function createHttpTransport(opts: SensemuHttpTransportOptions = {}): SensemuTransport {
  const baseUrl = (opts.baseUrl ?? SENSEMU_DEFAULT_BASE_URL).replace(/\/+$/, '')
  const timeoutMs = opts.timeoutMs ?? 3000
  const fetchImpl = opts.fetch ?? globalThis.fetch

  return async <TRes, TBody>(req: SensemuProtocolRequest<TRes, TBody>): Promise<TRes> => {
    const controller = new AbortController()
    const timer = setTimeout(() => controller.abort(), timeoutMs)
    try {
      const res = await fetchImpl(`${baseUrl}${req.path}`, {
        method: req.method,
        headers: req.body !== undefined ? { 'Content-Type': 'application/json' } : undefined,
        body: req.body !== undefined ? JSON.stringify(req.body) : undefined,
        signal: controller.signal,
      })
      if (!res.ok) {
        throw new SensemuProtocolError(
          `sensemu HTTP ${res.status} on ${req.method} ${req.path}`,
          { method: req.method, path: req.path, status: res.status },
        )
      }
      const data: unknown = await res.json()
      return parseSensemuResponse<TRes>(data, req)
    } finally {
      clearTimeout(timer)
    }
  }
}
