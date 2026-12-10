#!/usr/bin/env node
import { createSensemuClient } from './client.js'
import type { SensemuPreset } from './types.js'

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

async function main() {
  const { pos, flags } = parseArgs(process.argv.slice(2))
  const cmd = pos[0] ?? 'status'

  if (cmd === 'help' || cmd === '--help' || flags.help) {
    console.log(`sensemu - 6-DoF Android sensor emulator CLI

Usage:
  sensemu status [--serial <id>] [--port <n>] [--pretty]
  sensemu enable [handheld_browse|handheld_walk|desk_touch]
  sensemu disable
  sensemu preset <passthrough|handheld_browse|handheld_walk|desk_touch|shake>
  sensemu pose [--pitch <deg>] [--roll <deg>] [--yaw <deg>] [--lux <n>] [--proximity <cm>]
  sensemu tap [--nx 0.5] [--ny 0.5] [--intensity 1.0] [--duration 65]
  sensemu shake [--duration 1200] [--intensity 1.0]
  sensemu config [--step-mode passthrough|override] [--dc-policy monitor|block] [--noise 1.0]
  sensemu sensors`)
    return
  }

  const client = createSensemuClient({
    serial: typeof flags.serial === 'string' ? flags.serial : undefined,
    devicePort: typeof flags.port === 'string' ? Number(flags.port) : undefined,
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
      out = await client.enable((pos[1] as Exclude<SensemuPreset, 'passthrough'>) ?? 'handheld_browse')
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
      })
      break
    case 'tap':
      out = await client.impulse({
        type: 'tap',
        nx: flags.nx !== undefined ? Number(flags.nx) : 0.5,
        ny: flags.ny !== undefined ? Number(flags.ny) : 0.5,
        intensity: flags.intensity !== undefined ? Number(flags.intensity) : 1.0,
        durationMs: flags.duration !== undefined ? Number(flags.duration) : 65,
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
      })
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
