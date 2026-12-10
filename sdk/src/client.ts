import { execFile } from 'node:child_process'
import { promisify } from 'node:util'
import type {
  SensemuClientOptions,
  SensemuConfigInput,
  SensemuImpulseInput,
  SensemuOverrideInput,
  SensemuPoseInput,
  SensemuPreset,
  SensemuSensorsResponse,
  SensemuStatus,
} from './types.js'

const execFileAsync = promisify(execFile)

export class SensemuClient {
  readonly serial?: string
  readonly adbPath: string
  readonly devicePort: number
  readonly localPort: number
  readonly autoForward: boolean
  readonly timeoutMs: number

  private forwarded = false

  constructor(opts: SensemuClientOptions = {}) {
    this.serial = opts.serial
    this.adbPath = opts.adbPath ?? 'adb'
    this.devicePort = opts.devicePort ?? 17920
    this.localPort = opts.localPort ?? this.devicePort
    this.autoForward = opts.autoForward ?? true
    this.timeoutMs = opts.timeoutMs ?? 3000
  }

  get baseUrl(): string {
    return `http://127.0.0.1:${this.localPort}`
  }

  async ensureForward(): Promise<void> {
    if (this.forwarded || !this.autoForward) return
    const args: string[] = []
    if (this.serial) args.push('-s', this.serial)
    args.push('forward', `tcp:${this.localPort}`, `tcp:${this.devicePort}`)
    await execFileAsync(this.adbPath, args, { timeout: this.timeoutMs })
    this.forwarded = true
  }

  async removeForward(): Promise<void> {
    if (!this.forwarded) return
    const args: string[] = []
    if (this.serial) args.push('-s', this.serial)
    args.push('forward', '--remove', `tcp:${this.localPort}`)
    try {
      await execFileAsync(this.adbPath, args, { timeout: this.timeoutMs })
    } catch {
      // ignore cleanup failures
    }
    this.forwarded = false
  }

  private async request<T>(method: 'GET' | 'POST', path: string, body?: unknown): Promise<T> {
    await this.ensureForward()
    const controller = new AbortController()
    const timer = setTimeout(() => controller.abort(), this.timeoutMs)
    try {
      const res = await fetch(`${this.baseUrl}${path}`, {
        method,
        headers: body !== undefined ? { 'Content-Type': 'application/json' } : undefined,
        body: body !== undefined ? JSON.stringify(body) : undefined,
        signal: controller.signal,
      })
      if (!res.ok) {
        throw new Error(`sensemu HTTP ${res.status} on ${method} ${path}`)
      }
      return (await res.json()) as T
    } catch (err) {
      // Reset forward flag so next call retries adb forward if device reconnected
      this.forwarded = false
      throw err
    } finally {
      clearTimeout(timer)
    }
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
    return this.request<SensemuStatus>('GET', '/status')
  }

  sensors(): Promise<SensemuSensorsResponse> {
    return this.request<SensemuSensorsResponse>('GET', '/sensors')
  }

  enable(preset: Exclude<SensemuPreset, 'passthrough'> = 'handheld_browse'): Promise<SensemuStatus> {
    return this.request<SensemuStatus>('POST', '/enable', { preset })
  }

  disable(): Promise<SensemuStatus> {
    return this.request<SensemuStatus>('POST', '/disable', {})
  }

  setPreset(preset: SensemuPreset): Promise<SensemuStatus> {
    return this.request<SensemuStatus>('POST', '/preset', { preset })
  }

  setPose(pose: SensemuPoseInput): Promise<SensemuStatus> {
    return this.request<SensemuStatus>('POST', '/pose', pose)
  }

  impulse(input: SensemuImpulseInput): Promise<{ ok: boolean }> {
    return this.request<{ ok: boolean }>('POST', '/impulse', input)
  }

  shake(durationMs = 1200, intensity = 1.0): Promise<{ ok: boolean }> {
    return this.impulse({ type: 'shake', durationMs, intensity })
  }

  config(cfg: SensemuConfigInput): Promise<SensemuStatus> {
    return this.request<SensemuStatus>('POST', '/config', cfg)
  }

  override(input: SensemuOverrideInput): Promise<{ ok: boolean }> {
    return this.request<{ ok: boolean }>('POST', '/override', input)
  }

  clearOverrides(): Promise<{ ok: boolean }> {
    return this.request<{ ok: boolean }>('POST', '/override/clear', {})
  }
}

export function createSensemuClient(opts?: SensemuClientOptions): SensemuClient {
  return new SensemuClient(opts)
}
