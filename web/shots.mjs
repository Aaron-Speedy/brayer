// shots.mjs: the gallery (web/index.html) in headless Chromium, driven
// through the DevTools protocol: each scene's screenshot and its numbers
// (the first picture's time, frame times while it moves) on a desktop
// profile and on a phone's (412x915 CSS pixels at 2.625 device pixels
// each, touch, the CPU slowed 4x: a mid-range phone's CPU, roughly; the
// GPU stays this machine's). Screenshots land in .work/shots/.
//   node web/shots.mjs [scene ...]       (after sh web/build.sh)
//   CHROMIUM=path; PROFILES=desktop,phone; SECONDS=6 (each scene's run)
import http from 'node:http';
import { spawn } from 'node:child_process';
import { readFileSync, writeFileSync, mkdirSync, rmSync, existsSync } from 'node:fs';
import path from 'node:path';

const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
const out = path.join(root, '.work/shots');
mkdirSync(out, { recursive: true });
const types = { '.html': 'text/html', '.js': 'text/javascript', '.wasm': 'application/wasm', '.glb': 'model/gltf-binary' };
const server = http.createServer((req, res) => {
  const u = new URL(req.url, 'http://x');
  try {
    const f = path.join(root, 'web', path.normalize(u.pathname === '/' ? '/index.html' : u.pathname));
    const b = readFileSync(f);
    res.writeHead(200, { 'content-type': types[path.extname(f)] || 'application/octet-stream' });
    res.end(b);
  } catch { res.writeHead(404); res.end(); }
});
await new Promise(r => server.listen(0, '127.0.0.1', r));
const base = `http://127.0.0.1:${server.address().port}/index.html`;

const prof = path.join(out, 'profile');
rmSync(prof, { recursive: true, force: true });
const chrome = spawn(process.env.CHROMIUM || 'chromium', ['--headless=new', `--user-data-dir=${prof}`, '--no-first-run',
  '--remote-debugging-port=0', '--use-angle=gl', '--enable-gpu', '--ignore-gpu-blocklist', '--disable-gpu-vsync',
  '--disable-frame-rate-limit', 'about:blank'], { stdio: 'ignore', detached: true });
const done = () => { try { process.kill(-chrome.pid, 'SIGKILL'); } catch {} server.close(); };
let port = 0;
for (let i = 0; i < 200 && !port; i++) {
  const f = path.join(prof, 'DevToolsActivePort');
  if (existsSync(f)) port = +readFileSync(f, 'utf8').split('\n')[0];
  else await new Promise(r => setTimeout(r, 100));
}
if (!port) { done(); throw new Error('no DevTools port'); }
const pages = await (await fetch(`http://127.0.0.1:${port}/json/list`)).json();
const ws = new WebSocket(pages.find(p => p.type === 'page').webSocketDebuggerUrl);
await new Promise(r => ws.addEventListener('open', r, { once: true }));
let id = 0;
const waiting = new Map();
ws.addEventListener('message', ev => {
  const m = JSON.parse(ev.data);
  if (m.id && waiting.has(m.id)) { waiting.get(m.id)(m); waiting.delete(m.id); }
});
const cdp = (method, params = {}) => new Promise(r => { const k = ++id; waiting.set(k, r); ws.send(JSON.stringify({ id: k, method, params })); });
const evaluate = async expr => (await cdp('Runtime.evaluate', { expression: expr, returnByValue: true })).result?.result?.value;
const sleep = ms => new Promise(r => setTimeout(r, ms));

const profiles = {
  desktop: { w: 1280, h: 800, dpr: 1, mobile: false, cpu: 1, tier: 2 },
  phone: { w: 412, h: 915, dpr: 2.625, mobile: true, cpu: 4, tier: 1 },
};
const which = process.argv.slice(2).length ? process.argv.slice(2).map(Number) : [0, 1, 2, 3, 4];
const NAMES = ['plant', 'materials', 'valve', 'shaders', 'assembly'];
const secs = +(process.env.SECONDS || 6);
const rows = [];
for (const pn of (process.env.PROFILES || 'desktop,phone').split(',')) {
  const p = profiles[pn];
  await cdp('Emulation.setDeviceMetricsOverride', { width: p.w, height: p.h, deviceScaleFactor: p.dpr, mobile: p.mobile });
  await cdp('Emulation.setTouchEmulationEnabled', { enabled: p.mobile });
  await cdp('Emulation.setCPUThrottlingRate', { rate: p.cpu });
  for (const s of which) {
    await cdp('Page.navigate', { url: `${base}?scene=${s}&tier=${p.tier}&turn` });
    const t0 = Date.now();
    let r = null;
    while (Date.now() - t0 < 60000) {
      await sleep(250);
      r = JSON.parse(await evaluate('JSON.stringify(window.gallery || null)') || 'null');
      if (r && (r.error || (r.ready && r.imagesDone >= r.images))) break;
    }
    // frame times while the camera turns (turn: a little each frame, so
    // every scene draws every frame), then the picture
    await evaluate('window.gallery.frames.length = 0');
    await sleep(secs * 1000);
    r = JSON.parse(await evaluate('JSON.stringify(window.gallery)'));
    const fr = r.frames.slice().sort((a, b) => a - b), med = fr.length ? fr[fr.length >> 1] : NaN;
    const p90 = fr.length ? fr[Math.floor(fr.length * 0.9)] : NaN;
    const shot = await cdp('Page.captureScreenshot', { format: 'png' });
    const file = path.join(out, `${NAMES[s]}-${pn}.png`);
    if (shot.result) writeFileSync(file, Buffer.from(shot.result.data, 'base64'));
    rows.push({ profile: pn, scene: NAMES[s], tier: r.tier, first: r.first, median: med, p90, frames: fr.length, error: r.error });
    console.log(`${pn.padEnd(8)} ${NAMES[s].padEnd(10)} ${r.tier.padEnd(7)} first picture ${(r.first / 1000).toFixed(2)} s, ` +
      `${fr.length} frames: median ${med.toFixed(1)} ms, 90th ${p90.toFixed(1)} ms${r.error ? '  ERROR ' + r.error : ''}   ${path.relative(root, file)}`);
  }
}
writeFileSync(path.join(out, 'numbers.json'), JSON.stringify(rows, null, 1));
ws.close();
done();
