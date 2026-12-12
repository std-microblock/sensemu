#!/usr/bin/env node
import { createSensemuClient } from './client.js'
import { SENSEMU_DEFAULT_BASE_URL } from './protocol.js'
import type { SensemuActivePreset, SensemuPreset } from './types.js'

function parseArgs(argv: string[]) {
  const flags: Record<string, string | boolean> = {}
  const pos: string[] = []
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i]
    if (a.startsWith('--')) {
      const eq = a.indexOf('=')
      if (eq > 0) {
        flags[a.slice(2, eq)] = a.slice(eq + 1)
      } else {
        const next = argv[i + 1]
        if (next && !next.startsWith('--')) {
          flags[a.slice(2)] = next
          i++
        } else {
          flags[a.slice(2)] = true
        }
      }
    } else {
      pos.push(a)
    }
  }
  return { pos, flags }
}

function resolveBaseUrl(flags: Record<string, string | boolean>): string {
  if (typeof flags.url === 'string') return flags.url
  if (typeof flags.port === 'string') return `http://127.0.0.1:${Number(flags.port)}`
  return process.env.SENSEMU_URL || SENSEMU_DEFAULT_BASE_URL
}

async function main() {
  const { pos, flags } = parseArgs(process.argv.slice(2))
  const cmd = pos[0] ?? 'status'

  if (cmd === 'help' || cmd === '--help' || flags.help) {
    console.log(`sensemu - 6-DoF Android sensor emulator HTTP protocol CLI

Usage:
  sensemu status [--url <http://host:port>] [--port <n>] [--timeout <ms>] [--pretty]
  sensemu enable [handheld_browse|handheld_walk|desk_touch|shake]
  sensemu disable
  sensemu preset <passthrough|handheld_browse|handheld_walk|desk_touch|shake>
  sensemu pose [--pitch <deg>] [--roll <deg>] [--yaw <deg>] [--lux <n>] [--proximity <cm>] [--pressure <hPa>] [--orientation <n>]
  sensemu shake [--duration 1200] [--intensity 1.0]
  sensemu config [--step-mode passthrough|override] [--dc-policy monitor|block] [--noise 1.0] [--spoof-touch-id true|false] [--touch-device-id <id>]
  sensemu override --type <sensorType> [--values <v1,v2,...>] [--duration <ms>]
  sensemu clear-overrides
  sensemu sensors

Environment:
  SENSEMU_URL   Default control server base URL (default: ${SENSEMU_DEFAULT_BASE_URL})`)
    return
  }

  const client = createSensemuClient({
    baseUrl: resolveBaseUrl(flags),
    timeoutMs: flags.timeout !== undefined ? Number(flags.timeout) : undefined,
  })

  let out: unknown
  switch (cmd) {
    case 'status':
      out = await client.status()
      break
    case 'sensors':
      out = await client.sensors()
      break
    case 'enable':
      out = await client.enable((pos[1] as SensemuActivePreset) ?? 'handheld_browse')
      break
    case 'disable':
      out = await client.disable()
      break
    case 'preset':
      if (!pos[1]) throw new Error('Usage: sensemu preset <name>')
      out = await client.setPreset(pos[1] as SensemuPreset)
      break
    case 'pose':
      out = await client.setPose({
        pitchDeg: flags.pitch !== undefined ? Number(flags.pitch) : undefined,
        rollDeg: flags.roll !== undefined ? Number(flags.roll) : undefined,
        yawDeg: flags.yaw !== undefined ? Number(flags.yaw) : undefined,
        lux: flags.lux !== undefined ? Number(flags.lux) : undefined,
        proximity: flags.proximity !== undefined ? Number(flags.proximity) : undefined,
        pressure: flags.pressure !== undefined ? Number(flags.pressure) : undefined,
        deviceOrientation: flags.orientation !== undefined ? Number(flags.orientation) : undefined,
      })
      break
    case 'shake':
      out = await client.shake(
        flags.duration !== undefined ? Number(flags.duration) : 1200,
        flags.intensity !== undefined ? Number(flags.intensity) : 1.0,
      )
      break
    case 'config':
      out = await client.config({
        stepMode:
          typeof flags['step-mode'] === 'string'
            ? (flags['step-mode'] as 'passthrough' | 'override')
            : undefined,
        directChannelPolicy:
          typeof flags['dc-policy'] === 'string'
            ? (flags['dc-policy'] as 'monitor' | 'block')
            : undefined,
        noiseScale: flags.noise !== undefined ? Number(flags.noise) : undefined,
        spoofTouchDeviceId:
          flags['spoof-touch-id'] !== undefined
            ? flags['spoof-touch-id'] === true ||
              String(flags['spoof-touch-id']).toLowerCase() === 'true' ||
              String(flags['spoof-touch-id']) === '1'
            : undefined,
        touchDeviceId:
          flags['touch-device-id'] !== undefined ? Number(flags['touch-device-id']) : undefined,
      })
      break
    case 'override':
      if (flags.type === undefined) throw new Error('Usage: sensemu override --type <sensorType> [--values v1,v2,...]')
      out = await client.override({
        type: Number(flags.type),
        values:
          typeof flags.values === 'string'
            ? flags.values.split(',').map((v) => Number(v.trim()))
            : undefined,
        durationMs: flags.duration !== undefined ? Number(flags.duration) : undefined,
      })
      break
    case 'clear-overrides':
      out = await client.clearOverrides()
      break
    default:
      throw new Error(`Unknown command: ${cmd}. Run 'sensemu help'.`)
  }

  console.log(JSON.stringify(out, null, flags.pretty ? 2 : 0))
}

main().catch((err) => {
  console.error(err instanceof Error ? err.message : String(err))
  process.exit(1)
})
