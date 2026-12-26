#!/usr/bin/env node
// Interactive Playwright E2E test connecting the REAL web/ installer page in
// headless Chromium to a LIVE headless tamapoke-emu process (real TamaPoke.ino
// + real sdmon.cpp + real save.cpp) over a Web Serial bridge.
//
//   node tools/web_e2e/run_e2e.mjs
//
// Drives 7 end-to-end user scenarios with zero network access:
//   1. Offline GitHub Releases API fallback (HTTP 403 -> local release notes)
//   2. Connect, STATS handshake, and downgrade protection gate (v5.1.0 < v5.2.0)
//   3. Save backup download, IndexedDB vault, CHARIZARD Lv.36 summary, unblock flash
//   4. Region pack sync with fault-injected mid-PUT disconnect + SUM Retry resume + cries.pak
//   5. Custom cry .adp validation (bad header refused before serial; valid 25.adp written)
//   6. Save restore with pre-restore safety snapshot, IMPORT, ESP.restart, auto-reconnect
//   7. Unmounted SD card detection + Format card (SD MOUNT FORMAT) recovery
import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync, mkdirSync } from 'node:fs';
import { createServer } from 'node:http';
import { tmpdir } from 'node:os';
import { dirname, extname, join, normalize, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { chromium } from 'playwright';
import { crc32 } from '../../web/packs.js';
import { verifyBackup } from '../../web/savefile.js';

const here = dirname(fileURLToPath(import.meta.url));
const root = resolve(here, '../..');
const emuBin = process.env.TAMA_EMU_BIN || join(root, 'tools/emu/tamapoke-emu');
const monsDir = join(root, 'tools/sdcard/mons');

const MIME = {
  '.html': 'text/html; charset=utf-8',
  '.js': 'application/javascript; charset=utf-8',
  '.mjs': 'application/javascript; charset=utf-8',
  '.css': 'text/css; charset=utf-8',
  '.json': 'application/json; charset=utf-8',
  '.md': 'text/markdown; charset=utf-8',
  '.png': 'image/png',
  '.svg': 'image/svg+xml',
  '.woff2': 'font/woff2',
  '.bin': 'application/octet-stream',
  '.pak': 'application/octet-stream',
};

function makePak(entries) {
  const enc = new TextEncoder();
  const names = entries.map((e) => enc.encode(e.name));
  let total = 6;
  entries.forEach((e, i) => { total += 1 + names[i].length + 4 + e.data.length; });
  const out = new Uint8Array(total);
  const view = new DataView(out.buffer);
  out.set(enc.encode('TPAK'), 0);
  view.setUint16(4, entries.length, true);
  let at = 6;
  entries.forEach((e, i) => {
    out[at++] = names[i].length;
    out.set(names[i], at);
    at += names[i].length;
    view.setUint32(at, e.data.length, true);
    at += 4;
  });
  for (const e of entries) { out.set(e.data, at); at += e.data.length; }
  return Buffer.from(out);
}

function makeCry(rate = 16000, stepIdx = 0, payloadBytes = 256) {
  const out = new Uint8Array(12 + payloadBytes);
  out.set([0x54, 0x43, 0x52, 0x59], 0); // TCRY
  out[4] = rate & 0xff;
  out[5] = (rate >> 8) & 0xff;
  out[8] = stepIdx;
  for (let i = 0; i < payloadBytes; i++) out[12 + i] = (i * 37 + 0x13) & 0xff;
  return out;
}

function buildFixtures() {
  for (const f of ['p001.bin', 'p076.bin', 'p151.bin', 'thumbs.bin']) {
    if (!existsSync(join(monsDir, f))) {
      throw new Error(`Missing ${join(monsDir, f)}; run python3 tools/unpack_bundle.py`);
    }
  }
  const kantoEntries = ['p001.bin', 'p076.bin', 'p151.bin', 'thumbs.bin'].map((name) => ({
    name: `mons/${name}`,
    data: new Uint8Array(readFileSync(join(monsDir, name))),
  }));
  const kantoPak = makePak(kantoEntries);
  const kantoCrc = crc32(new Uint8Array(kantoPak));

  const cryEntries = [1, 25, 151].map((dex) => ({
    name: `cries/c${String(dex).padStart(3, '0')}.adp`,
    data: makeCry(16000, dex % 40, 256),
  }));
  const criesPak = makePak(cryEntries);
  const criesCrc = crc32(new Uint8Array(criesPak));

  const paksJson = {
    schema: 1,
    regions: {
      kanto: { index: 0, bytes: kantoPak.length, crc32: kantoCrc, sprites: kantoEntries.length },
    },
    cries: { index: 99, file: 'cries.pak', bytes: criesPak.length, crc32: criesCrc, files: cryEntries.length },
  };
  return { kantoPak, criesPak, paksJson };
}

function startStaticServer(fixtures) {
  return new Promise((done) => {
    const server = createServer((req, res) => {
      const urlPath = (req.url || '/').split('?', 1)[0];
      if (urlPath === '/web/paks.json') {
        res.writeHead(200, { 'Content-Type': 'application/json; charset=utf-8' });
        res.end(JSON.stringify(fixtures.paksJson));
        return;
      }
      if (urlPath === '/web/sprites-kanto.pak') {
        res.writeHead(200, { 'Content-Type': 'application/octet-stream', 'Content-Length': String(fixtures.kantoPak.length) });
        res.end(fixtures.kantoPak);
        return;
      }
      if (urlPath === '/web/cries.pak') {
        res.writeHead(200, { 'Content-Type': 'application/octet-stream', 'Content-Length': String(fixtures.criesPak.length) });
        res.end(fixtures.criesPak);
        return;
      }
      if (urlPath === '/' || urlPath === '/web') {
        res.writeHead(302, { Location: '/web/index.html' });
        res.end();
        return;
      }
      const rel = normalize(urlPath).replace(/^(\.\.(\/|\\|$))+/, '').replace(/^\/+/, '');
      if (!rel.startsWith('web/') && !rel.startsWith('docs/')) {
        res.writeHead(404);
        res.end('not found');
        return;
      }
      const full = join(root, rel);
      if (!existsSync(full)) {
        res.writeHead(404);
        res.end('not found');
        return;
      }
      res.writeHead(200, { 'Content-Type': MIME[extname(full)] || 'application/octet-stream' });
      res.end(readFileSync(full));
    });
    server.listen(0, '127.0.0.1', () => {
      const addr = server.address();
      done({ server, baseUrl: `http://127.0.0.1:${addr.port}` });
    });
  });
}

function makeFakeReleases() {
  const manifest = (version) => JSON.stringify({
    name: 'TamaPoke',
    version,
    new_install_prompt_erase: true,
    builds: [{
      chipFamily: 'ESP32-S3',
      parts: [
        { path: 'firmware/bootloader.bin?v=0000000000000001', offset: 0 },
        { path: 'firmware/partitions.bin?v=0000000000000002', offset: 0x8000 },
        { path: 'firmware/boot_app0.bin?v=0000000000000003', offset: 0xe000 },
        { path: 'firmware/app.bin?v=0000000000000004', offset: 0x10000 },
      ],
    }],
  });
  return {
    list: JSON.stringify([
      {
        id: 510,
        tag_name: 'v5.1.0',
        name: 'TamaPoke v5.1.0',
        draft: false,
        prerelease: false,
        published_at: '2026-12-01T00:00:00Z',
        body: 'Older stable release for downgrade guard E2E.',
        html_url: 'https://github.com/eperdeme/TamaPoke/releases/tag/v5.1.0',
      },
      {
        id: 520,
        tag_name: 'v5.2.0',
        name: 'TamaPoke v5.2.0',
        draft: false,
        prerelease: false,
        published_at: '2026-12-20T00:00:00Z',
        body: 'Current firmware release matching the live emulator.',
        html_url: 'https://github.com/eperdeme/TamaPoke/releases/tag/v5.2.0',
      },
    ]),
    manifests: {
      'v5.1.0': manifest('5.1.0'),
      'v5.2.0': manifest('5.2.0'),
    },
  };
}

class EmuBridge {
  constructor({ savePath, sdDir, sdUnmounted = false }) {
    this.savePath = savePath;
    this.sdDir = sdDir;
    this.sdUnmounted = sdUnmounted;
    this.proc = null;
    this.page = null;
    this.portOpen = false;
    this.autoRestart = true;
    this.dropAfterAcks = null;
    this.seenAcks = 0;
    this.stopping = false;
    this.outBuf = '';
    this.exited = null;
  }

  async start() {
    this.stopping = false;
    const args = ['--headless', '--save', this.savePath, '--sd-dir', this.sdDir];
    if (this.sdUnmounted) args.push('--sd-unmounted');
    const proc = spawn(emuBin, args, { stdio: ['pipe', 'pipe', 'pipe'] });
    this.proc = proc;
    this.outBuf = '';
    let resolveExit;
    this.exited = new Promise((r) => { resolveExit = r; });

    proc.stdout.on('data', (chunk) => {
      const text = chunk.toString('latin1');
      this.outBuf += text;
      if (this.dropAfterAcks !== null) {
        const matches = text.match(/^#$/gm);
        if (matches) this.seenAcks += matches.length;
        if (this.seenAcks >= this.dropAfterAcks) {
          this.dropAfterAcks = null;
          this.seenAcks = 0;
          void this.simulateCableDrop();
          return;
        }
      }
      if (this.portOpen && this.page && !this.page.isClosed()) {
        const b64 = chunk.toString('base64');
        this.page.evaluate((d) => window.__emuPushRx(d), b64).catch(() => {});
      }
    });
    proc.stderr.on('data', (chunk) => {
      process.stderr.write(`[emu-stderr] ${chunk.toString()}`);
    });
    proc.on('close', () => {
      const wasCurrent = this.proc === proc;
      resolveExit();
      if (!wasCurrent || this.stopping) return;
      this.portOpen = false;
      this.proc = null;
      if (this.page && !this.page.isClosed()) {
        this.page.evaluate(() => window.__emuNotifyDisconnect()).catch(() => {});
      }
      if (this.autoRestart) {
        setTimeout(() => {
          if (this.stopping) return;
          void this.start().then(async () => {
            await this.waitForOutput('TamaPoke fw v', 10000);
            if (this.page && !this.page.isClosed()) {
              await this.page.evaluate(() => window.__emuNotifyConnect()).catch(() => {});
            }
          });
        }, 250);
      }
    });

    await this.waitForOutput('TamaPoke fw v', 15000);
  }

  async simulateCableDrop() {
    this.portOpen = false;
    if (this.page && !this.page.isClosed()) {
      await this.page.evaluate(() => window.__emuNotifyDisconnect()).catch(() => {});
    }
    if (this.proc) {
      const old = this.proc;
      this.proc = null;
      old.kill('SIGTERM');
      await new Promise((r) => setTimeout(r, 200));
    }
    // Respawn on the same SD directory so SUM skips the files already flushed before drop.
    await this.start();
  }

  async waitForOutput(needle, timeoutMs = 10000) {
    const start = Date.now();
    while (Date.now() - start < timeoutMs) {
      if (this.outBuf.includes(needle)) return true;
      await new Promise((r) => setTimeout(r, 25));
    }
    throw new Error(`Timed out waiting for emulator output: ${needle}\nGot:\n${this.outBuf.slice(-1000)}`);
  }

  async sendDirect(line) {
    assert(this.proc && this.proc.stdin.writable, 'emulator stdin unavailable');
    this.outBuf = '';
    this.proc.stdin.write(`${line}\n`);
  }

  async writeFromBrowser(b64) {
    if (!this.proc || !this.proc.stdin.writable) throw new Error('Port closed');
    const buf = Buffer.from(b64, 'base64');
    await new Promise((resolve, reject) => {
      this.proc.stdin.write(buf, (err) => (err ? reject(err) : resolve()));
    });
  }

  async stop() {
    this.stopping = true;
    this.autoRestart = false;
    this.portOpen = false;
    if (this.proc) {
      const p = this.proc;
      this.proc = null;
      try { p.stdin.end(); } catch {}
      const timer = setTimeout(() => { try { p.kill('SIGKILL'); } catch {} }, 3000);
      await this.exited;
      clearTimeout(timer);
    }
  }
}

async function installSerialShim(page, bridge) {
  bridge.page = page;
  await page.exposeFunction('__emuOpen', async () => {
    if (!bridge.proc) await bridge.start();
    bridge.portOpen = true;
  });
  await page.exposeFunction('__emuWrite', async (b64) => {
    await bridge.writeFromBrowser(b64);
  });
  await page.exposeFunction('__emuClose', async () => {
    bridge.portOpen = false;
  });
  await page.addInitScript(() => {
    const listeners = new Map();
    const fire = (type, detail) => {
      for (const fn of listeners.get(type) || []) fn(detail);
    };
    let rxController = null;
    let granted = false;

    const toB64 = (bytes) => {
      let s = '';
      for (let i = 0; i < bytes.length; i += 0x4000) {
        s += String.fromCharCode(...bytes.subarray(i, i + 0x4000));
      }
      return btoa(s);
    };
    const fromB64 = (b64) => {
      const bin = atob(b64);
      const out = new Uint8Array(bin.length);
      for (let i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
      return out;
    };

    const port = {
      getInfo() { return { usbVendorId: 0x303a, usbProductId: 0x1001 }; },
      async open() {
        await window.__emuOpen();
        this.readable = new ReadableStream({
          start(controller) { rxController = controller; },
          cancel() { rxController = null; },
        });
        this.writable = new WritableStream({
          async write(chunk) {
            const bytes = chunk instanceof Uint8Array ? chunk : new Uint8Array(chunk.buffer || chunk);
            await window.__emuWrite(toB64(bytes));
          },
          close() {},
        });
      },
      async close() {
        rxController = null;
        await window.__emuClose();
      },
    };

    window.__emuPushRx = (b64) => {
      if (!rxController) return;
      try { rxController.enqueue(fromB64(b64)); } catch {}
    };
    window.__emuNotifyDisconnect = () => {
      if (rxController) {
        try { rxController.close(); } catch {}
        rxController = null;
      }
      fire('disconnect', { target: port });
    };
    window.__emuNotifyConnect = () => {
      fire('connect', { target: port });
    };

    const serial = {
      async requestPort() { granted = true; return port; },
      async getPorts() { return granted ? [port] : []; },
      addEventListener(type, fn) {
        if (!listeners.has(type)) listeners.set(type, new Set());
        listeners.get(type).add(fn);
      },
      removeEventListener(type, fn) {
        listeners.get(type)?.delete(fn);
      },
    };
    Object.defineProperty(navigator, 'serial', { value: serial, configurable: true });
  });
}

async function seedSave(savePath, sdDir) {
  const b = new EmuBridge({ savePath, sdDir, sdUnmounted: false });
  b.autoRestart = false;
  await b.start();
  await b.sendDirect('EGG 6 0');
  await b.waitForOutput('DONE', 5000);
  await b.sendDirect('LVL 36');
  await b.waitForOutput('lvl=36', 5000);
  await b.sendDirect('IV 29 25 27 31');
  await b.waitForOutput('DONE', 5000);
  await b.sendDirect('PARTY 25');
  await b.waitForOutput('DONE', 5000);
  await b.sendDirect('STATS');
  await b.waitForOutput('DONE', 5000);
  await b.stop();
}

async function waitText(page, selector, needle, timeoutMs = 15000) {
  try {
    await page.waitForFunction(
      ({ sel, txt }) => (document.querySelector(sel)?.textContent || '').includes(txt),
      { sel: selector, txt: needle },
      { timeout: timeoutMs },
    );
  } catch (err) {
    const actual = await page.locator(selector).textContent().catch(() => '<missing>');
    throw new Error(`Timed out waiting for ${selector} to include "${needle}" (got "${actual}")`);
  }
}

async function main() {
  if (!existsSync(emuBin)) {
    throw new Error(`Emulator binary not found at ${emuBin}; run bash tools/emu/build.sh`);
  }
  const tmp = mkdtempSync(join(tmpdir(), 'tamapoke-webe2e-'));
  const fixtures = buildFixtures();
  const releases = makeFakeReleases();
  const { server, baseUrl } = await startStaticServer(fixtures);
  const launchEnv = { ...process.env };
  const pwLibRoot = '/tmp/pw-libs/usr/lib/x86_64-linux-gnu';
  if (existsSync(pwLibRoot)) {
    const extra = `${pwLibRoot}:${join(pwLibRoot, 'nss')}`;
    launchEnv.LD_LIBRARY_PATH = launchEnv.LD_LIBRARY_PATH ? `${extra}:${launchEnv.LD_LIBRARY_PATH}` : extra;
  }
  const browser = await chromium.launch({ headless: true, env: launchEnv });

  let bridge = null;
  let unmountedBridge = null;
  try {
    // ------------------------------------------------------------------
    // Scenario 1: Offline GitHub Releases API fallback (HTTP 403)
    // ------------------------------------------------------------------
    {
      const ctx = await browser.newContext();
      const page = await ctx.newPage();
      await page.route('https://unpkg.com/**', (route) => route.fulfill({
        status: 200, contentType: 'application/javascript', body: 'window.lucide = { createIcons() {} };',
      }));
      await page.route('https://api.github.com/**', (route) => route.fulfill({ status: 403, body: 'rate limited' }));
      await page.goto(`${baseUrl}/web/index.html`, { waitUntil: 'networkidle' });
      const notes = await page.locator('#release-notes-body').textContent();
      assert(notes && notes.trim().length > 100 && !notes.includes('has not been published'),
        'Scenario 1: expected offline fallback to load docs/release-notes/v*.md');
      await ctx.close();
      console.log('PASS web_e2e [1/7] offline GitHub API fallback loads local release notes');
    }

    // ------------------------------------------------------------------
    // Scenarios 2-6: Full interactive board session
    // ------------------------------------------------------------------
    const savePath = join(tmp, 'board.nvs');
    const sdDir = join(tmp, 'sd');
    mkdirSync(sdDir, { recursive: true });
    await seedSave(savePath, sdDir);

    bridge = new EmuBridge({ savePath, sdDir });
    await bridge.start();

    const ctx = await browser.newContext({ acceptDownloads: true });
    const page = await ctx.newPage();
    page.on('dialog', async (dialog) => { await dialog.accept(); });
    await page.route('https://unpkg.com/**', (route) => route.fulfill({
      status: 200, contentType: 'application/javascript', body: 'window.lucide = { createIcons() {} };',
    }));
    await page.route('https://api.github.com/**', (route) => route.fulfill({
      status: 200, contentType: 'application/json', body: releases.list,
    }));
    await page.route('https://raw.githubusercontent.com/**/v5.1.0/web/manifest.json', (route) => route.fulfill({
      status: 200, contentType: 'application/json', body: releases.manifests['v5.1.0'],
    }));
    await page.route('https://raw.githubusercontent.com/**/v5.2.0/web/manifest.json', (route) => route.fulfill({
      status: 200, contentType: 'application/json', body: releases.manifests['v5.2.0'],
    }));

    await installSerialShim(page, bridge);
    await page.goto(`${baseUrl}/web/index.html`, { waitUntil: 'networkidle' });

    // Scenario 2: Connect + STATS + downgrade protection
    await page.click('#connect');
    await waitText(page, '#connection-state', 'Board E0E0E0E0E0E0');
    await waitText(page, '#connection-state', 'v5.2.0');
    await page.locator('.edition-option').filter({ hasText: 'v5.1.0' }).locator('label').click();
    await waitText(page, '#advice-status', 'OLDER than the v5.2.0');
    assert.equal(await page.locator('#flash-activate').isDisabled(), true,
      'Scenario 2: downgrade must block Install firmware before backup');
    console.log('PASS web_e2e [2/7] connect handshake and downgrade protection gate');

    // Scenario 3: Save backup + IndexedDB vault + unblock downgrade
    const [download] = await Promise.all([
      page.waitForEvent('download'),
      page.click('#backup'),
    ]);
    const backupPath = join(tmp, download.suggestedFilename());
    await download.saveAs(backupPath);
    const backupText = readFileSync(backupPath, 'utf8');
    const verified = verifyBackup(backupText);
    assert(verified.blob.length > 500 && verified.board === 'E0E0E0E0E0E0', 'Scenario 3: downloaded backup invalid');
    await waitText(page, '#save-status', 'CHARIZARD Lv.36');
    await waitText(page, '#history', 'CHARIZARD Lv.36');
    assert.equal(await page.locator('#flash-activate').isDisabled(), false,
      'Scenario 3: backing up must unblock Install firmware for downgrade');
    console.log('PASS web_e2e [3/7] save backup download, IndexedDB history, and downgrade unblock');

    // Scenario 4: Pack sync with fault-injected mid-PUT disconnect + Retry SUM resume + cries.pak
    // p001.bin is 124,363 bytes (61 blocks of 2,048 bytes), so dropping after 70 acks lets
    // p001.bin finish completely on disk while dropping partway through p076.bin.
    await page.click('#select-needed');
    assert(await page.locator('.pack-option[data-region="kanto"] input').isChecked(), 'Kanto should be selected');
    bridge.dropAfterAcks = 70;
    await page.click('#install');
    await waitText(page, '#pack-status', 'Install stopped:', 30000);
    await waitText(page, '#pack-status button', 'Retry', 5000);

    // Pressing Retry while disconnected must tell the player to reconnect and keep Retry
    await page.click('#pack-status button');
    await waitText(page, '#pack-status', 'Connect the board again, then press Retry.', 5000);

    // Reconnect and click Retry -> SUM skips p001.bin already written before drop
    await page.click('#connect');
    await waitText(page, '#connection-state', 'Board E0E0E0E0E0E0', 15000);
    await waitText(page, '#pack-status button', 'Retry', 5000);
    await page.click('#pack-status button');
    await waitText(page, '.pack-option[data-region="kanto"] .pack-state', 'Current', 45000);
    const logAfterKanto = await page.locator('#log').textContent();
    assert(logAfterKanto.includes('1 of 4 files were already there'),
      `Scenario 4: expected SUM to skip completed p001.bin on Retry; log tail:\n${logAfterKanto.slice(-600)}`);

    // Also install optional cries.pak through the real UI
    await page.locator('.pack-option[data-region="cries"] label').click();
    await page.click('#install');
    await waitText(page, '.pack-option[data-region="cries"] .pack-state', 'Current', 30000);
    await waitText(page, '#pack-status', '1 pack installed', 15000);
    assert(existsSync(join(sdDir, 'cries/c025.adp')), 'Scenario 4: cries/c025.adp not written to SD');
    console.log('PASS web_e2e [4/7] mid-pack disconnect, Retry SUM resume, Kanto + Cries commit');

    // Scenario 5: Custom cry validation (reject bad .adp, accept valid 25.adp)
    const badAdp = join(tmp, 'bad.adp');
    writeFileSync(badAdp, Buffer.from('NOT_A_CRY_FILE_12345'));
    await page.setInputFiles('#cry-pack-files', badAdp);
    await waitText(page, '#pack-status', 'Cry pack upload failed:', 10000);

    const goodAdp = join(tmp, '25.adp');
    writeFileSync(goodAdp, Buffer.from(makeCry(16000, 7, 192)));
    await page.setInputFiles('#cry-pack-files', goodAdp);
    await waitText(page, '#pack-status', '1 cry file ready', 15000);
    assert.equal(readFileSync(join(sdDir, 'cries/c025.adp')).length, 12 + 192,
      'Scenario 5: uploaded 25.adp did not replace cries/c025.adp');
    console.log('PASS web_e2e [5/7] custom cry validation rejects bad file and uploads valid 25.adp');

    // Scenario 6: Save restore + pre-restore snapshot + ESP.restart + auto-reconnect
    await bridge.sendDirect('EGG 129 0');
    await bridge.waitForOutput('DONE', 5000);
    await bridge.sendDirect('LVL 5');
    await bridge.waitForOutput('lvl=5', 5000);
    await new Promise((r) => setTimeout(r, 50));

    await page.setInputFiles('#restore', backupPath);
    await waitText(page, '#save-status', 'Restored.', 30000);
    await waitText(page, '#history', 'kept before a restore', 10000);
    await waitText(page, '#log', 'Found the board again after the restore.', 25000);
    await waitText(page, '#connection-state', 'Board E0E0E0E0E0E0', 15000);

    // Take a fresh backup to prove the live board genuinely restored CHARIZARD Lv.36
    const [dlAfter] = await Promise.all([
      page.waitForEvent('download'),
      page.click('#backup'),
    ]);
    const afterPath = join(tmp, 'after-restore.tpsave');
    await dlAfter.saveAs(afterPath);
    verifyBackup(readFileSync(afterPath, 'utf8'));
    await waitText(page, '#save-status', 'CHARIZARD Lv.36', 15000);
    console.log('PASS web_e2e [6/7] save restore, pre-restore vault copy, restart, and auto-reconnect');

    await ctx.close();
    await bridge.stop();
    bridge = null;

    // ------------------------------------------------------------------
    // Scenario 7: Unmounted SD card & Format card recovery
    // ------------------------------------------------------------------
    {
      const unmountedSave = join(tmp, 'unmounted.nvs');
      const unmountedSd = join(tmp, 'sd-unmounted');
      unmountedBridge = new EmuBridge({ savePath: unmountedSave, sdDir: unmountedSd, sdUnmounted: true });
      await unmountedBridge.start();

      const ctx7 = await browser.newContext();
      const page7 = await ctx7.newPage();
      page7.on('dialog', async (dialog) => { await dialog.accept(); });
      await page7.route('https://unpkg.com/**', (route) => route.fulfill({
        status: 200, contentType: 'application/javascript', body: 'window.lucide = { createIcons() {} };',
      }));
      await page7.route('https://api.github.com/**', (route) => route.fulfill({ status: 403, body: 'offline' }));
      await installSerialShim(page7, unmountedBridge);
      await page7.goto(`${baseUrl}/web/index.html`, { waitUntil: 'networkidle' });

      await page7.click('#connect');
      await waitText(page7, '#pack-status button', 'Format card', 15000);
      await page7.click('#pack-status button');
      await waitText(page7, '#pack-status', 'formatted and ready', 15000);
      await waitText(page7, '.pack-option[data-region="kanto"] .pack-state', 'Not installed', 15000);
      await ctx7.close();
      await unmountedBridge.stop();
      unmountedBridge = null;
      console.log('PASS web_e2e [7/7] unmounted SD detection and SD MOUNT FORMAT recovery');
    }

    console.log('PASS interactive browser E2E: 7 scenarios verified against live headless firmware');
  } finally {
    if (bridge) await bridge.stop();
    if (unmountedBridge) await unmountedBridge.stop();
    await browser.close();
    server.close();
    rmSync(tmp, { recursive: true, force: true });
  }
}

main().catch((err) => {
  console.error(`FAIL web_e2e: ${err.stack || err.message}`);
  process.exitCode = 1;
});
