#!/usr/bin/env node
import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import { spawn } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const CHROMIUM = process.env.CHROMIUM_BIN || '/snap/bin/chromium';
const TIMEOUT_MS = 90_000;

const MIME = {
  '.html': 'text/html; charset=utf-8',
  '.js':   'application/javascript; charset=utf-8',
  '.css':  'text/css; charset=utf-8',
  '.png':  'image/png',
  '.gif':  'image/gif',
};

let doneResolve, doneReject;
const donePromise = new Promise((res, rej) => { doneResolve = res; doneReject = rej; });

const server = http.createServer((req, res) => {
  const url = new URL(req.url, 'http://127.0.0.1');

  if (req.method === 'POST' && url.pathname === '/upload') {
    const rawName = url.searchParams.get('name') || '';
    const safeName = path.basename(rawName);
    if (!safeName || safeName !== rawName) {
      res.writeHead(400);
      res.end('invalid filename');
      return;
    }
    const chunks = [];
    req.on('data', c => chunks.push(c));
    req.on('end', () => {
      const buf = Buffer.concat(chunks);
      const outPath = path.join(__dirname, safeName);
      fs.writeFileSync(outPath, buf);
      console.log(`[server] Saved ${safeName} (${(buf.length / 1024).toFixed(1)} KB)`);
      res.writeHead(200);
      res.end('ok');
    });
    return;
  }

  if (req.method === 'POST' && url.pathname === '/done') {
    const chunks = [];
    req.on('data', c => chunks.push(c));
    req.on('end', () => {
      const msg = Buffer.concat(chunks).toString('utf8');
      res.writeHead(200);
      res.end('ok');
      if (msg.startsWith('ERR:')) doneReject(new Error(msg));
      else doneResolve(msg);
    });
    return;
  }

  if (req.method === 'GET') {
    const rel = url.pathname === '/' ? 'ui_options_demo.html' : path.basename(url.pathname);
    const filePath = path.join(__dirname, rel);
    if (!fs.existsSync(filePath) || fs.statSync(filePath).isDirectory()) {
      res.writeHead(404);
      res.end('not found');
      return;
    }
    const ext = path.extname(filePath);
    res.writeHead(200, { 'Content-Type': MIME[ext] || 'application/octet-stream' });
    fs.createReadStream(filePath).pipe(res);
    return;
  }

  res.writeHead(405);
  res.end('method not allowed');
});

await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
const { port } = server.address();
const targetUrl = `http://127.0.0.1:${port}/ui_options_demo.html?export=all`;
console.log(`[render] Serving ${__dirname} on http://127.0.0.1:${port}`);
console.log(`[render] Launching ${CHROMIUM}`);

const child = spawn(CHROMIUM, [
  '--headless=new',
  '--no-sandbox',
  '--disable-gpu',
  '--disable-dev-shm-usage',
  '--window-size=1280,900',
  targetUrl,
], { stdio: ['ignore', 'pipe', 'pipe'] });

child.stdout.on('data', d => process.stdout.write(`[chrome] ${d}`));
child.stderr.on('data', d => {
  const s = d.toString();
  if (!s.includes('Failed to call method: org.freedesktop.DBus')) {
    process.stderr.write(`[chrome] ${s}`);
  }
});

const timer = setTimeout(() => {
  doneReject(new Error(`Timed out after ${TIMEOUT_MS / 1000}s`));
}, TIMEOUT_MS);

try {
  const result = await donePromise;
  clearTimeout(timer);
  console.log(`[render] Export completed: ${result}`);
} finally {
  try { child.kill('SIGTERM'); } catch {}
  server.close();
}
