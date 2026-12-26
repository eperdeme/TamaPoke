import { cp, mkdir, mkdtemp, readFile, readdir, writeFile } from 'node:fs/promises';
import { spawn } from 'node:child_process';
import { tmpdir } from 'node:os';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import assert from 'node:assert/strict';
import { runCommand } from './bounded.mjs';
import { testPolicy } from './backends.mjs';

const here = dirname(fileURLToPath(import.meta.url));
const root = resolve(here, '../../..');

async function runWholeBoard(emulator, root, directory, checked) {
  const sketch = join(directory, 'TamaPoke');
  await mkdir(sketch);
  for (const file of await readdir(root)) {
    if (file === 'TamaPoke.ino' || /\.(cpp|h)$/.test(file) || file === 'partitions.csv') {
      await cp(join(root, file), join(sketch, file));
    }
  }
  const build = join(directory, 'board-build');
  const fqbn = 'esp32:esp32:esp32s3:CDCOnBoot=default,FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB';
  await checked('compile-whole-board', ['arduino-cli', 'compile', '--fqbn', fqbn, '--build-path', build,
    '--build-property', 'compiler.cpp.extra_flags=-DTAMA_ESP_EMU_BOARD', sketch], { timeoutMs: 600000 });
  await checked('partition-contract-whole-board', ['python3', join(root, 'tools/check_installer.py'), '--partitions',
    join(build, 'TamaPoke.ino.partitions.bin')], {
    timeoutMs: 10000,
    required: ['PASS compiled partition contract:', 'PASS compiled partition negative controls:'],
  });
  const table = await readFile(join(build, 'TamaPoke.ino.partitions.bin'));
  let state = null;
  for (let at = 0; at + 32 <= table.length && table.readUInt16LE(at) === 0x50AA; at += 32) {
    if (table.subarray(at + 12, at + 28).toString('ascii').split('\0')[0] === 'tpstate') {
      state = { offset: table.readUInt32LE(at + 4), size: table.readUInt32LE(at + 8) };
    }
  }
  assert(state, 'reserved tpstate partition must exist');
  const canary = Buffer.alloc(state.size);
  for (let i = 0; i < canary.length; i++) canary[i] = (i * 17 + 0x5A) & 255;
  const flash = join(directory, 'board-flash.bin');
  const merged = await readFile(join(build, 'TamaPoke.ino.merged.bin'));
  canary.copy(merged, state.offset);
  await writeFile(flash, merged);

  async function spawnBoard(label) {
    const args = ['--chip', 'esp32s3', '--firmware', flash,
      '--elf', join(build, 'TamaPoke.ino.elf'), '--psram-size', '8M',
      '--save-state', '--timeout', '180s', '--net', 'user,restrict=yes', '--log-color', 'never'];
    const child = spawn(emulator, args, { stdio: ['pipe', 'pipe', 'pipe'] });
    let out = '';
    child.stdout.on('data', (chunk) => { out += chunk.toString('latin1'); });
    child.stderr.on('data', (chunk) => { out += chunk.toString('latin1'); });
    const exited = new Promise((r) => child.once('close', (code, sig) => r({ code, sig })));
    const waitFor = async (needle, from = 0, timeoutMs = 45000) => {
      const deadline = Date.now() + timeoutMs;
      while (Date.now() < deadline) {
        const tail = out.slice(from);
        if (needle instanceof RegExp) {
          const m = needle.exec(tail);
          if (m) return from + m.index + m[0].length;
        } else {
          const idx = tail.indexOf(needle);
          if (idx >= 0) return from + idx + needle.length;
        }
        if (out.includes('Guru Meditation') || out.includes('Task watchdog got triggered') ||
            out.includes('Stack canary watchpoint triggered') || out.includes('Firmware abort')) {
          await writeFile(join(directory, `${label}.log`), out);
          throw new Error(`whole-board panic/watchdog during ${label}:\n${out.slice(-3000)}`);
        }
        await new Promise((r) => setTimeout(r, 30));
      }
      await writeFile(join(directory, `${label}.log`), out);
      throw new Error(`whole-board timeout waiting for "${needle}" in ${label}:\n${out.slice(-3000)}`);
    };
    const sendCmd = async (cmd, expect = 'DONE', timeoutMs = 20000) => {
      const from = out.length;
      child.stdin.write(`${cmd}\n`);
      await waitFor(expect, from, timeoutMs);
      return out.slice(from);
    };
    const stop = async () => {
      await writeFile(join(directory, `${label}.log`), out);
      if (child.exitCode === null) {
        try { child.kill('SIGTERM'); } catch {}
      }
      await Promise.race([exited, new Promise((r) => setTimeout(r, 3000))]);
    };
    return { child, waitFor, sendCmd, stop, getOut: () => out, exited };
  }

  // Boot 1: Starter -> Level 60 -> Gym Battle -> Audio -> Stack HWM -> EXPORT -> WIPE
  const b1 = await spawnBoard('board-boot1');
  let stackLine = '';
  let exportLines = [];
  try {
    await b1.waitFor('TamaPoke fw v', 0, 60000);
    const st0 = await b1.sendCmd('STACK');
    const m0 = st0.match(/STACK loop_hwm=(\d+) screen=(\S+) flushes=(\d+) audio_samples=(\d+) psram=(\d+)/);
    assert(m0 && Number(m0[1]) >= 1024 && Number(m0[3]) >= 1 && m0[2] === 'region',
      `Boot 1 initial STACK unexpected: ${st0}`);
    await b1.sendCmd('TAP 233 138'); // Kanto region
    await b1.sendCmd('TAP 233 145'); // Bulbasaur starter
    await b1.sendCmd('HATCH');
    await b1.sendCmd('LVL 60', 'lvl=60');
    await b1.sendCmd('IV 31 31 31 31');
    for (let k = 0; k < 12; k++) {
      const sPre = await b1.sendCmd('STACK');
      if (sPre.includes('screen=main')) break;
      if (sPre.includes('screen=learn')) {
        await b1.sendCmd('TAP 233 354'); // LEARN_SKIP_Y + 20
        continue;
      }
      break;
    }
    await b1.sendCmd('SWIPE -1 0');   // WORLD
    await b1.sendCmd('TAP 147 281');  // ARENA (card 2)
    await b1.sendCmd('TAP 233 134');  // GYMS chooser
    await b1.sendCmd('TAP 233 138');  // Kanto ladder
    await b1.sendCmd('TAP 233 135');  // Brock -> team picker
    await b1.sendCmd('TAP 317 372');  // FIGHT -> battle
    const inBtl = await b1.sendCmd('STACK');
    assert(inBtl.includes('screen=battle'), `Expected screen=battle after entering Brock gym:\n${inBtl}`);
    // Drive turns with cell 0 center (149, 297): opens FIGHT, selects Move 0,
    // advances narration, and dismisses the win screen without opening BAG.
    let finished = false;
    for (let i = 0; i < 120; i++) {
      await b1.sendCmd('TAP 149 297');
      const s = await b1.sendCmd('STACK');
      if (s.includes('screen=main')) {
        stackLine = s;
        finished = true;
        break;
      }
    }
    assert(finished, 'Whole-board Brock battle did not return to screen=main within 120 taps');
    const ms = stackLine.match(/STACK loop_hwm=(\d+) screen=(\S+) flushes=(\d+) audio_samples=(\d+) psram=(\d+)/);
    assert(ms && Number(ms[1]) >= 1024, `Production 8KB loopTask stack margin too low: ${stackLine}`);
    assert(Number(ms[4]) > 0, `Core 0 audioTask produced zero samples: ${stackLine}`);
    const health = await b1.sendCmd('HEALTH');
    assert(health.includes('save=ok') && health.includes('collection=ok'),
      `Whole-board HEALTH unhealthy after battle:\n${health}`);
    const expOut = await b1.sendCmd('EXPORT', /\r?\nIMPORT\r?\n/, 45000);
    exportLines = expOut.split(/\r?\n/).filter((l) => l === 'IMPORT' || l.startsWith('IMPORT '));
    assert(exportLines.length > 5 && exportLines.at(-1) === 'IMPORT',
      `Whole-board EXPORT incomplete (${exportLines.length} lines)`);
    await b1.sendCmd('WIPE', 'DONE', 30000);
    await new Promise((r) => setTimeout(r, 800));
  } finally {
    await b1.stop();
  }

  // Boot 2: Confirm wiped -> IMPORT chunks -> commit & reboot
  const b2 = await spawnBoard('board-boot2');
  try {
    await b2.waitFor('TamaPoke fw v', 0, 60000);
    const stWiped = await b2.sendCmd('STACK');
    assert(stWiped.includes('screen=region'), `Expected wiped board on region:\n${stWiped}`);
    for (let i = 0; i < exportLines.length - 1; i++) {
      await b2.sendCmd(exportLines[i], 'IMPORT MORE', 15000);
    }
    await b2.sendCmd('IMPORT', 'IMPORT OK', 60000);
    await new Promise((r) => setTimeout(r, 800));
  } finally {
    await b2.stop();
  }

  // Boot 3: Fresh cold process verifies restored state, stack HWM, and tpstate canary
  const b3 = await spawnBoard('board-boot3');
  try {
    await b3.waitFor('TamaPoke fw v', 0, 60000);
    const stats = await b3.sendCmd('STATS');
    assert(stats.includes('spec=1 ') && stats.includes('nv=60 '),
      `Cold boot after IMPORT did not restore creature:\n${stats}`);
    const health = await b3.sendCmd('HEALTH');
    assert(health.includes('save=ok') && health.includes('collection=ok'),
      `Cold boot HEALTH unhealthy:\n${health}`);
    const st = await b3.sendCmd('STACK');
    const mf = st.match(/STACK loop_hwm=(\d+) screen=(\S+) flushes=(\d+) audio_samples=(\d+)/);
    assert(mf && Number(mf[1]) >= 1024, `Cold boot 8KB stack margin too low: ${st}`);
    const afterFlash = await readFile(flash);
    assert(canary.equals(afterFlash.subarray(state.offset, state.offset + state.size)),
      'whole-board firmware modified reserved tpstate partition');
    console.log(`PASS native whole-board interactive UI, battle, audio, save and 8KB stack: loop_hwm=${mf[1]} audio_samples=${mf[4]}`);
  } finally {
    await b3.stop();
  }
}

async function main() {
  assert(process.argv.length >= 3,
    'usage: node tools/emu/tests/native.mjs /path/to/esp-emu [--all | --negative-check | --whole-board | SUITE ...]');
  const emulator = resolve(process.argv[2]);
  const policy = await testPolicy();
  const wholeBoard = process.argv.length === 4 && process.argv[3] === '--whole-board';
  const negative = process.argv.length === 4 && process.argv[3] === '--negative-check';
  const suites = (wholeBoard || negative) ? (negative ? ['crc32_test'] : []) :
    process.argv.length === 4 && process.argv[3] === '--all' ? policy.native : process.argv.slice(3);
  for (const suite of suites) assert(policy.native.includes(suite), `unported native suite: ${suite}`);
  assert(new Set(suites).size === suites.length, 'duplicate native suites');
  const logRoot = process.env.TAMA_TEST_LOG_DIR || tmpdir();
  await mkdir(logRoot, { recursive: true });
  const directory = await mkdtemp(join(logRoot, 'tamapoke-native-'));
  console.log(`Native evidence and disposable flash: ${directory}`);
  async function checked(name, command, options = {}) {
    console.log(`CHECK native ${name}`);
    const progress = setInterval(() => console.log(`CHECK native ${name}: running`), 15000);
    let result;
    try { result = await runCommand(command, options); } finally { clearInterval(progress); }
    await writeFile(join(directory, `${name}.log`), result.output);
    await writeFile(join(directory, `${name}.result.json`), JSON.stringify({ ...result, output: undefined }));
    assert(result.ok, `${name}: ${result.failure}\n${result.output.slice(-6000)}`);
    return result.output;
  }
  await checked('version', [emulator, '--version'], { required: ['0.44.0'], timeoutMs: 10000 });
  if (wholeBoard) {
    await runWholeBoard(emulator, root, directory, checked);
    return;
  }
  const sketch = join(directory, 'native');
  await mkdir(sketch);
  for (const file of await readdir(root))
    if (file.endsWith('.h') || ['pet.cpp', 'party.cpp', 'inventory.cpp', 'i18n.cpp', 'save.cpp', 'nvsinfo.cpp', 'steps.cpp', 'world.cpp',
      ...(suites.length ? ['gbsynth.cpp', 'battle.cpp', 'link.cpp', 'wild.cpp'] : [])].includes(file))
      await cp(join(root, file), join(sketch, file));
  await cp(join(root, 'partitions.csv'), join(sketch, 'partitions.csv'));
  await cp(join(here, suites.length ? 'native/suite.ino' : 'native/native.ino'), join(sketch, 'native.ino'));
  if (suites.length) {
    await cp(join(here, 'test_nvs.h'), join(sketch, 'test_nvs.h'));
    const declarations = [], entries = [];
    for (const suite of suites) {
      const source = await readFile(join(here, `${suite}.cpp`), 'utf8');
      const seed = Number(source.match(/uint32_t\s+g_seed\s*=\s*([^;]+)/)?.[1] || 12345);
      assert(Number.isInteger(seed), `unsupported native seed: ${suite}`);
      const symbol = `tamaNative_${suite}`;
      await cp(join(here, `${suite}.cpp`), join(sketch, `${suite}.h`));
      await writeFile(join(sketch, `${suite}.cpp`), `#define main ${symbol}\n#include "${suite}.h"\n`);
      declarations.push(`int ${symbol}();`);
      entries.push(`  {${JSON.stringify(suite)}, ${symbol}, ${seed}u}`);
    }
    await writeFile(join(sketch, 'suite_config.h'),
      declarations.join('\n') + '\nconst NativeSuite NATIVE_SUITES[] = {\n' + entries.join(',\n') + '\n};\n');
  }
  const build = join(directory, 'build');
  const fqbn = 'esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB';
  const compile = (name = 'compile') => checked(name, ['arduino-cli', 'compile', '--fqbn', fqbn, '--build-path', build,
    ...(suites.length ? ['--build-property', 'compiler.cpp.extra_flags=-DTAMA_NATIVE_TEST -UNDEBUG'] : []), sketch],
    { timeoutMs: 600000 });
  await compile();
  await checked('partition-contract', ['python3', join(root, 'tools/check_installer.py'), '--partitions',
    join(build, 'native.ino.partitions.bin')], { timeoutMs: 10000,
    required: ['PASS compiled partition contract:', 'PASS compiled partition negative controls:'] });
  const flash = join(directory, 'flash.bin');
  const table = await readFile(join(build, 'native.ino.partitions.bin'));
  const reserved = [];
  for (let at = 0; at + 32 <= table.length && table.readUInt16LE(at) === 0x50AA; at += 32) {
    if (table.subarray(at + 12, at + 28).toString('ascii').split('\0')[0] === 'tpstate')
      reserved.push({ offset: table.readUInt32LE(at + 4), size: table.readUInt32LE(at + 8) });
  }
  assert.equal(reserved.length, 1, 'reserved app-state partition must be present once');
  const state = reserved[0];
  // Non-erased data makes an accidental initialization or erase observable.
  const canary = Buffer.alloc(state.size);
  for (let index = 0; index < canary.length; ++index) canary[index] = (index * 17 + 0x5A) & 255;
  async function seedFlash() {
    const image = await readFile(join(build, 'native.ino.merged.bin'));
    assert(state.offset + state.size <= image.length, 'reserved region exceeds the flash image');
    canary.copy(image, state.offset);
    await writeFile(flash, image);
  }
  async function checkReserved() {
    const image = await readFile(flash);
    assert(canary.equals(image.subarray(state.offset, state.offset + state.size)),
      'firmware modified the unused app-state reservation');
  }
  await seedFlash();
  const command = [emulator, '--chip', 'esp32s3', '--firmware', flash,
    '--elf', join(build, 'native.ino.elf'), '--psram-size', '8M', '--save-state', '--timeout', suites.length ? '300s' : '90s',
    '--net', 'user,restrict=yes', '--log-color', 'never'];
  if (suites.length) {
    const select = (index) => ['--inject-on', 'MILESTONE native-suite-ready', '--inject', `${index}\\n`];
    async function runSuites(suffix = '') {
      for (const [index, suite] of suites.entries()) {
        await seedFlash();
        const complete = `PASS native-suite-complete ${suite} result=0`;
        const output = await checked(`${suite}${suffix}`, [...command, ...select(index), '--exit-on', complete], {
          timeoutMs: 310000, required: ['MILESTONE native-suite-ready', `MILESTONE native-suite-started ${suite}`, complete],
          rejected: ['FAIL', 'Timeout reached', 'Firmware abort', 'Task watchdog got triggered', 'Restarting emulator'],
        });
        const started = [...output.matchAll(/^MILESTONE native-suite-started (\w+)\r?$/gm)].map((match) => match[1]);
        const finished = [...output.matchAll(/^PASS native-suite-complete (\w+) result=0\r?$/gm)].map((match) => match[1]);
        assert.deepEqual(started, [suite], 'native suite missed its start or ran an unselected suite');
        assert.deepEqual(finished, [suite], 'native suite missed or repeated its completion');
        await checkReserved();
        console.log(`PASS native suite: ${suite}`);
        if (suite === 'collection_test')
          console.log('PASS historical NVS headroom recovered: low-space warning clears after verified migration cleanup');
      }
      console.log(`PASS native reserved app-state unchanged: ${suites.length} suites`);
      console.log(`PASS native-suite-matrix complete: ${suites.length}`);
    }
    await runSuites();
    if (negative) {
      const file = join(sketch, 'crc32.h');
      const original = await readFile(file, 'utf8');
      assert(original.split('0xEDB88320u').length === 2, 'native CRC mutation anchor must be unique');
      try {
        await writeFile(file, original.replace('0xEDB88320u', '0xEDB88321u'));
        await compile('compile-negative');
        await seedFlash();
        await checked('negative', [...command, ...select(0), '--exit-on', 'FAIL native-suite-complete crc32_test result=1'], {
          timeoutMs: 100000,
          required: ['MILESTONE native-suite-started crc32_test', 'FAIL  CRC-32 matches the published check value',
            'FAIL native-suite-complete crc32_test result=1'],
          rejected: ['PASS native-suite-matrix', 'Firmware abort', 'Task watchdog got triggered', 'Timeout reached'],
        });
        await checkReserved();
      } finally { await writeFile(file, original); }
      await compile('compile-restored');
      await runSuites('-restored');
      console.log('PASS native failure control: corrupted firmware rejected; restored assertions pass');
    }
    console.log(`PASS migrated native suites: ${suites.length}`);
    return;
  }
  const before = await readFile(flash);
  await checked('warm-reboot', [...command, '--exit-on', 'PASS native warm-reboot complete'], {
    timeoutMs: 100000,
    required: ['MILESTONE native-psram-allocation-verified', 'MILESTONE native-real-nvs-legacy-migration',
      'MILESTONE native-checkpoints-written-rebooting',
      'MILESTONE native-reboot-reloaded-checkpoints-and-rewards', 'PASS native warm-reboot complete'],
    rejected: ['FAIL native:', 'Guru Meditation', 'Timeout reached', 'Task watchdog got triggered'],
  });
  const after = await readFile(flash);
  await checkReserved();
  assert(before.length === after.length && !before.subarray(0x9000, 0xe000).equals(after.subarray(0x9000, 0xe000)),
    'native flash must contain actual NVS writes');
  assert(before.subarray(0x10000, 0x310000).equals(after.subarray(0x10000, 0x310000)),
    'storage probe must not modify its application partition');
  console.log('PASS native ROM boot, OPI PSRAM, real NVS migration and software reboot');
  const watchdog = await runCommand(command, {
    timeoutMs: 100000,
    required: ['MILESTONE native-cold-process-flash-persistence', 'MILESTONE native-watchdog-starvation-armed',
      'Task watchdog got triggered', 'loopTask (CPU 1)', 'Firmware abort'],
    rejected: ['FAIL native:', 'Timeout reached'],
  });
  await writeFile(join(directory, 'cold-watchdog.log'), watchdog.output);
  assert(watchdog.code === 1 && watchdog.failure === 'exit=1 signal=none',
    `expected real task watchdog panic, not an unrelated failure: ${watchdog.failure}`);
  await checkReserved();
  console.log('PASS native cold-process persistence and intentional real task watchdog panic');
  await checked('post-panic', [...command, '--exit-on', 'PASS native storage-and-watchdog complete'], {
    timeoutMs: 100000,
    required: ['MILESTONE native-post-panic-process-persistence', 'PASS native storage-and-watchdog complete'],
    rejected: ['FAIL native:', 'Timeout reached', 'Task watchdog got triggered', 'Firmware abort'],
  });
  await checkReserved();
  console.log('PASS native reserved app-state unchanged across migration, reboots and panic');
  console.log('PASS native post-panic fresh-process persistence; automatic watchdog reboot is not emulated');
}

main().catch((error) => {
  console.error(`FAIL native gate: ${error.message}`);
  process.exitCode = 1;
});