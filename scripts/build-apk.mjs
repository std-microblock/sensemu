import { execFileSync } from 'node:child_process'
import { copyFileSync, existsSync, mkdirSync, readdirSync, rmSync, statSync } from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const __dirname = path.dirname(fileURLToPath(import.meta.url))
const rootDir = path.resolve(__dirname, '..')

const sdkRoot =
  process.env.ANDROID_HOME ||
  process.env.ANDROID_SDK_ROOT ||
  path.join(process.env.LOCALAPPDATA || '', 'Android', 'Sdk')

function latestDir(parent) {
  if (!existsSync(parent)) throw new Error(`Missing directory: ${parent}`)
  const entries = readdirSync(parent)
    .filter((name) => statSync(path.join(parent, name)).isDirectory())
    .sort((a, b) => a.localeCompare(b, undefined, { numeric: true }))
  if (!entries.length) throw new Error(`No entries in ${parent}`)
  return path.join(parent, entries[entries.length - 1])
}

function findJavaFiles(dir) {
  const out = []
  for (const entry of readdirSync(dir)) {
    const full = path.join(dir, entry)
    if (statSync(full).isDirectory()) out.push(...findJavaFiles(full))
    else if (entry.endsWith('.java')) out.push(full)
  }
  return out
}

const buildToolsDir = latestDir(path.join(sdkRoot, 'build-tools'))
const platformJar = path.join(sdkRoot, 'platforms', 'android-35', 'android.jar')
if (!existsSync(platformJar)) {
  throw new Error(`Missing android-35 platform jar: ${platformJar}`)
}

const isWin = process.platform === 'win32'
const aapt2 = path.join(buildToolsDir, isWin ? 'aapt2.exe' : 'aapt2')
const d8 = path.join(buildToolsDir, isWin ? 'd8.bat' : 'd8')
const zipalign = path.join(buildToolsDir, isWin ? 'zipalign.exe' : 'zipalign')
const apksigner = path.join(buildToolsDir, isWin ? 'apksigner.bat' : 'apksigner')

const nativeDir = path.join(rootDir, 'build', 'android', 'arm64-v8a', 'release')
const soMain = path.join(nativeDir, 'libsensemu.so')
const soVerify = path.join(nativeDir, 'libsensemu_verify.so')
if (!existsSync(soMain) || !existsSync(soVerify)) {
  throw new Error(`Native .so files missing in ${nativeDir}. Run 'xmake -a' first.`)
}

const workDir = path.join(rootDir, 'build', 'apk-work')
rmSync(workDir, { recursive: true, force: true })
mkdirSync(workDir, { recursive: true })

const resZip = path.join(workDir, 'res.zip')
const genJavaDir = path.join(workDir, 'gen')
const stubClassesDir = path.join(workDir, 'stub-classes')
const appClassesDir = path.join(workDir, 'app-classes')
const dexDir = path.join(workDir, 'dex')
const apkStagingDir = path.join(workDir, 'staging')
mkdirSync(genJavaDir, { recursive: true })
mkdirSync(stubClassesDir, { recursive: true })
mkdirSync(appClassesDir, { recursive: true })
mkdirSync(dexDir, { recursive: true })
mkdirSync(path.join(apkStagingDir, 'lib', 'arm64-v8a'), { recursive: true })

const run = (cmd, args, opts = {}) => {
  console.log('>', path.basename(cmd), args.join(' '))
  execFileSync(cmd, args, { stdio: 'inherit', shell: cmd.endsWith('.bat'), ...opts })
}

// 1. Compile & link Android resources
run(aapt2, ['compile', '--dir', path.join(rootDir, 'app', 'res'), '-o', resZip])

const linkedApk = path.join(workDir, 'linked.apk')
run(aapt2, [
  'link',
  '-I', platformJar,
  '--manifest', path.join(rootDir, 'app', 'AndroidManifest.xml'),
  '-A', path.join(rootDir, 'app', 'assets'),
  '--java', genJavaDir,
  '--min-sdk-version', '30',
  '--target-sdk-version', '35',
  '-o', linkedApk,
  resZip,
])

// 2. Compile compile-only Xposed stubs
const stubFiles = findJavaFiles(path.join(rootDir, 'app', 'xposed-stubs'))
run('javac', ['-encoding', 'UTF-8', '-source', '11', '-target', '11', '-d', stubClassesDir, ...stubFiles])

// 3. Compile App + Xposed entry sources
const appFiles = [
  ...findJavaFiles(path.join(rootDir, 'app', 'src')),
  ...findJavaFiles(genJavaDir),
]
const cpSep = isWin ? ';' : ':'
run('javac', [
  '-encoding', 'UTF-8',
  '-source', '11',
  '-target', '11',
  '-classpath', `${platformJar}${cpSep}${stubClassesDir}`,
  '-d', appClassesDir,
  ...appFiles,
])

// 4. Convert classes to DEX (excluding xposed-stubs!)
const classFiles = []
const collectClass = (d) => {
  for (const e of readdirSync(d)) {
    const f = path.join(d, e)
    if (statSync(f).isDirectory()) collectClass(f)
    else if (e.endsWith('.class')) classFiles.push(f)
  }
}
collectClass(appClassesDir)
run(d8, ['--min-api', '30', '--lib', platformJar, '--output', dexDir, ...classFiles])

// 5. Pack classes.dex + native .so into linkedApk (uncompressed for clean alignment)
copyFileSync(path.join(dexDir, 'classes.dex'), path.join(apkStagingDir, 'classes.dex'))
copyFileSync(soMain, path.join(apkStagingDir, 'lib', 'arm64-v8a', 'libsensemu.so'))
copyFileSync(soVerify, path.join(apkStagingDir, 'lib', 'arm64-v8a', 'libsensemu_verify.so'))

run('jar', ['uf0', linkedApk, '-C', apkStagingDir, 'classes.dex', '-C', apkStagingDir, 'lib'])

// 6. Zipalign (page-align shared libs)
const alignedApk = path.join(workDir, 'aligned.apk')
run(zipalign, ['-p', '-f', '4', linkedApk, alignedApk])

// 7. Sign APK
const keystoreDir = path.join(rootDir, '.keystore')
mkdirSync(keystoreDir, { recursive: true })
const keystorePath = path.join(keystoreDir, 'debug.keystore')
if (!existsSync(keystorePath)) {
  run('keytool', [
    '-genkeypair',
    '-v',
    '-keystore', keystorePath,
    '-storepass', 'android',
    '-alias', 'sensemu',
    '-keypass', 'android',
    '-keyalg', 'RSA',
    '-keysize', '2048',
    '-validity', '10000',
    '-dname', 'CN=sensemu,O=sensemu,C=US',
  ])
}

const outApk = path.join(rootDir, 'build', 'sensemu.apk')
run(apksigner, [
  'sign',
  '--ks', keystorePath,
  '--ks-pass', 'pass:android',
  '--ks-key-alias', 'sensemu',
  '--key-pass', 'pass:android',
  '--out', outApk,
  alignedApk,
])

console.log(`\nAPK built successfully: ${outApk}`)
