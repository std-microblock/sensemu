import {
  SENSEMU_DEFAULT_BASE_URL,
  createHttpTransport,
  sensemuProtocol,
  type SensemuHttpTransportOptions,
  type SensemuProtocolRequest,
  type SensemuTransport,
} from './protocol.js'
import type {
  SensemuActivePreset,
  SensemuConfigInput,
  SensemuOkResponse,
  SensemuOverrideInput,
  SensemuPoseInput,
  SensemuPreset,
  SensemuSensorsResponse,
  SensemuStatus,
} from './types.js'

export interface SensemuClientOptions extends SensemuHttpTransportOptions {
  /** Optional custom transport (overrides default HTTP fetch transport). */
  transport?: SensemuTransport
}

export class SensemuClient {
  readonly baseUrl: string
  readonly timeoutMs: number
  private readonly transport: SensemuTransport

  constructor(opts: SensemuClientOptions | string = {}) {
    const normalized: SensemuClientOptions = typeof opts === 'string' ? { baseUrl: opts } : opts
    this.baseUrl = (normalized.baseUrl ?? SENSEMU_DEFAULT_BASE_URL).replace(/\/+$/, '')
    this.timeoutMs = normalized.timeoutMs ?? 3000
    this.transport =
      normalized.transport ??
      createHttpTransport({
        baseUrl: this.baseUrl,
        timeoutMs: this.timeoutMs,
        fetch: normalized.fetch,
      })
  }

  send<TRes, TBody = unknown>(req: SensemuProtocolRequest<TRes, TBody>): Promise<TRes> {
    return this.transport(req)
  }

  async ping(): Promise<boolean> {
    try {
      const s = await this.status()
      return Boolean(s.ok && s.hook.sendEvents)
    } catch {
      return false
    }
  }

  status(): Promise<SensemuStatus> {
    return this.send(sensemuProtocol.status())
  }

  sensors(): Promise<SensemuSensorsResponse> {
    return this.send(sensemuProtocol.sensors())
  }

  enable(preset: SensemuActivePreset = 'handheld_browse'): Promise<SensemuStatus> {
    return this.send(sensemuProtocol.enable(preset))
  }

  disable(): Promise<SensemuStatus> {
    return this.send(sensemuProtocol.disable())
  }

  setPreset(preset: SensemuPreset): Promise<SensemuStatus> {
    return this.send(sensemuProtocol.setPreset(preset))
  }

  setPose(pose: SensemuPoseInput): Promise<SensemuStatus> {
    return this.send(sensemuProtocol.setPose(pose))
  }

  shake(durationMs = 1200, intensity = 1.0): Promise<SensemuOkResponse> {
    return this.send(sensemuProtocol.shake({ durationMs, intensity }))
  }

  config(cfg: SensemuConfigInput): Promise<SensemuStatus> {
    return this.send(sensemuProtocol.config(cfg))
  }

  override(input: SensemuOverrideInput): Promise<SensemuOkResponse> {
    return this.send(sensemuProtocol.override(input))
  }

  clearOverrides(): Promise<SensemuOkResponse> {
    return this.send(sensemuProtocol.clearOverrides())
  }
}

export function createSensemuClient(opts?: SensemuClientOptions | string): SensemuClient {
  return new SensemuClient(opts)
}
