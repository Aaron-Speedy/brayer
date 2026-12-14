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
import { readFileSync, writeFileSync, mkdirSync, rmSync, existsSync, readdirSync } from 'node:fs';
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

// A browser of its own for each scene: browsers keep compiled programs
// between pages (in memory, whatever the flags say), so a scene after
// another would be measured with its programs already built. CACHE=1
// keeps the disk caches (a repeat visit), else they are off.
const prof = path.join(out, 'profile');
let chrome, ws, id = 0;
const waiting = new Map();
async function browser() {
  if (chrome) { try { process.kill(-chrome.pid, 'SIGKILL'); } catch {} await new Promise(r => setTimeout(r, 300)); }
  if (!process.env.CACHE || !chrome) rmSync(prof, { recursive: true, force: true });
  chrome = spawn(process.env.CHROMIUM || 'chromium', ['--headless=new', `--user-data-dir=${prof}`, '--no-first-run',
    '--remote-debugging-port=0', '--use-angle=gl', '--enable-gpu', '--ignore-gpu-blocklist', '--disable-gpu-vsync',
    '--disable-frame-rate-limit', ...(process.env.CACHE ? [] : ['--disable-gpu-shader-disk-cache']), 'about:blank'],
    { stdio: 'ignore', detached: true, env: { ...process.env, ...(process.env.CACHE ? {} : { MESA_SHADER_CACHE_DISABLE: 'true' }) } });
  let port = 0;
  rmSync(path.join(prof, 'DevToolsActivePort'), { force: true });
  for (let i = 0; i < 300 && !port; i++) {
    const f = path.join(prof, 'DevToolsActivePort');
    if (existsSync(f)) port = +readFileSync(f, 'utf8').split('\n')[0];
    else await new Promise(r => setTimeout(r, 100));
  }
  if (!port) { done(); throw new Error('no DevTools port'); }
  const pages = await (await fetch(`http://127.0.0.1:${port}/json/list`)).json();
  ws = new WebSocket(pages.find(p => p.type === 'page').webSocketDebuggerUrl);
  await new Promise(r => ws.addEventListener('open', r, { once: true }));
  ws.addEventListener('message', ev => {
    const m = JSON.parse(ev.data);
    if (m.id && waiting.has(m.id)) { waiting.get(m.id)(m); waiting.delete(m.id); }
  });
}
// CPU time (ms) of the browser's processes so far, by kind: the GPU
// process (where ANGLE and the driver compile), the page's renderer, the
// rest. From /proc: unlike the wall clock, load on the machine does not
// change it much
const HZ = 100;
function cpu() {
  const t = { gpu: 0, renderer: 0, other: 0 };
  for (const d of readdirSync('/proc')) {
    if (!/^\d+$/.test(d)) continue;
    let st, cmd;
    try { st = readFileSync(`/proc/${d}/stat`, 'utf8'); cmd = readFileSync(`/proc/${d}/cmdline`, 'utf8'); } catch { continue; }
    const f = st.slice(st.lastIndexOf(')') + 2).split(' ');
    if (+f[2] !== chrome.pid) continue;   // (its process group)
    const ms = (+f[11] + +f[12]) * 1000 / HZ;
    t[cmd.includes('--type=gpu-process') ? 'gpu' : cmd.includes('--type=renderer') ? 'renderer' : 'other'] += ms;
  }
  return t;
}
const done = () => { try { process.kill(-chrome.pid, 'SIGKILL'); } catch {} server.close(); };
const cdp = (method, params = {}) => new Promise(r => { const k = ++id; waiting.set(k, r); ws.send(JSON.stringify({ id: k, method, params })); });
const evaluate = async expr => (await cdp('Runtime.evaluate', { expression: expr, returnByValue: true })).result?.result?.value;
const sleep = ms => new Promise(r => setTimeout(r, ms));

const profiles = {
  desktop: { w: 1280, h: 800, dpr: 1, mobile: false, cpu: 1, tier: 2 },
  phone: { w: 412, h: 915, dpr: 2.625, mobile: true, cpu: 4, tier: 1 },
};
const which0 = process.argv.slice(2).length ? process.argv.slice(2).map(Number) : [0, 1, 2, 3, 4];
const which = Array.from({ length: +(process.env.REPS || 1) }, () => which0).flat();   // REPS: each scene again
const NAMES = ['plant', 'materials', 'valve', 'shaders', 'assembly'];
const secs = +(process.env.SECONDS || 6);
const rows = [];
for (const pn of (process.env.PROFILES || 'desktop,phone').split(',')) {
  const p = profiles[pn];
  for (const s of which) {
    await browser();
    await cdp('Emulation.setDeviceMetricsOverride', { width: p.w, height: p.h, deviceScaleFactor: p.dpr, mobile: p.mobile });
    await cdp('Emulation.setTouchEmulationEnabled', { enabled: p.mobile });
    await cdp('Emulation.setCPUThrottlingRate', { rate: p.cpu });
    // the GPU process started first (a WebGL page of nothing), as in a
    // browser already running: its start is the browser's, not the page's
    await cdp('Page.navigate', { url: 'data:text/html,<canvas></canvas><script>const g=document.querySelector("canvas").getContext("webgl2");g.clearColor(0,0,0,1);g.clear(g.COLOR_BUFFER_BIT);g.finish()</script>' });
    await sleep(1000);
    await cdp('Page.navigate', { url: 'about:blank' });
    await sleep(500);
    if (process.env.PROFILE) { await cdp('Profiler.enable'); await cdp('Profiler.setSamplingInterval', { interval: 500 }); await cdp('Profiler.start'); }
    const c0 = cpu();
    await cdp('Page.navigate', { url: `${base}?scene=${s}&tier=${p.tier}${process.env.FIRSTONLY ? '' : '&turn'}&trace${process.env.Q ? '&' + process.env.Q : ''}${process.env.SRC ? '=src' : ''}` });
    const t0 = Date.now();
    let r = null, c1 = null, c1full = null, cs = null;
    while (Date.now() - t0 < 60000) {
      await sleep(20);
      r = JSON.parse(await evaluate('JSON.stringify(window.gallery || null)') || 'null');
      if (r && r.marks && r.marks.start && !cs) cs = cpu();
      if (r && r.first && !c1) {
        c1 = cpu();
        if (process.env.PREVIEWSHOT && !r.full) {
          const shot = await cdp('Page.captureScreenshot', { format: 'png' });
          if (shot.result) writeFileSync(path.join(out, `${NAMES[s]}-${pn}-preview.png`), Buffer.from(shot.result.data, 'base64'));
        }
      }
      if (r && r.full && !c1full) c1full = cpu();
      if (process.env.PROFILE === 'start' && r && r.marks && r.marks.start && !r.__p) break;
      if (r && (r.error || (r.full && r.imagesDone >= r.images))) break;
    }
    c1 = c1 || cpu();
    c1full = c1full || cpu();
    if (process.env.PROFILE) {   // the page's own time to the first picture, by function (self time)
      const prof = (await cdp('Profiler.stop')).result.profile;
      const self = new Map(), dt = prof.timeDeltas, byId = new Map(prof.nodes.map(n => [n.id, n]));
      prof.samples.forEach((id, i) => { const n = byId.get(id), k = n.callFrame.functionName || '(' + n.callFrame.url.split('/').pop() + ')'; self.set(k, (self.get(k) || 0) + (dt[i] || 0) / 1000); });
      console.log('    ' + [...self].sort((a, b) => b[1] - a[1]).slice(0, 40).map(([k, v]) => `${k} ${v.toFixed(0)}`).join(', '));
      // inclusive: each sample counted once for every function on its stack
      const parent = new Map();
      for (const nd of prof.nodes) for (const c of nd.children || []) parent.set(c, nd.id);
      const inc = new Map();
      prof.samples.forEach((id, i) => {
        const seen = new Set();
        for (let x = id; x !== undefined; x = parent.get(x)) {
          const k = byId.get(x).callFrame.functionName;
          if (k && !seen.has(k)) { seen.add(k); inc.set(k, (inc.get(k) || 0) + (dt[i] || 0) / 1000); }
        }
      });
      console.log('    inclusive: ' + [...inc].sort((a, b) => b[1] - a[1]).slice(0, 40).map(([k, v]) => `${k} ${v.toFixed(0)}`).join(', '));
    }
    const used = k => c1[k] - c0[k];
    if (process.env.PROFILE === 'start') continue;
    if (cs) console.log(`    started (wasm and scene made): CPU ms gpu process ${cs.gpu - c0.gpu}, renderer ${cs.renderer - c0.renderer}`);
    console.log(`${pn.padEnd(8)} ${NAMES[s].padEnd(10)} to the first picture: CPU ms gpu process ${used('gpu')}, renderer ${used('renderer')}, ` +
      `(to the full: gpu ${c1full.gpu - c0.gpu}, renderer ${c1full.renderer - c0.renderer}) ` +
      `other ${used('other')}; ${r.programs.length} programs; wasm ${r.marks.wasm}, started ${r.marks.start}, warm begun ${r.marks.warm0}, warm done ${Math.round(r.warm)} ms, first picture ${Math.round(r.first)} ms, full ${Math.round(r.full)} ms`);
    if (process.env.TRACE) for (const [at, ms, st] of r.syncs) if (ms > 5) console.log(`    getError at ${at} ms waited ${ms} ms: ${st}`);
    if (process.env.TRACE) for (const g of r.programs)
      console.log(`    ${String(g.at).padStart(6)} ms  ${g.bytes.padEnd(12)} ${g.defs.split(' | ')[1].replace(/#define BR_(ES|ROOT) [^#]*/g, '').replace(/#define /g, '').trim()}`);
    if (process.env.SRC) {   // each program's sources, for measuring compiles outside the browser
      mkdirSync(path.join(out, 'src'), { recursive: true });
      r.programs.forEach((g, i) => g.src.forEach((t, k) => writeFileSync(path.join(out, 'src', `${NAMES[s]}-${String(i).padStart(2, '0')}.${k ? 'frag' : 'vert'}`), t)));
    }
    if (process.env.FIRSTONLY) {
      rows.push({ profile: pn, scene: NAMES[s], first: r.first, full: r.full, cpu: used('gpu') + used('renderer'),
                  cpufull: c1full.gpu - c0.gpu + c1full.renderer - c0.renderer, programs: r.programs.length });
      continue;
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
if (process.env.FIRSTONLY) {   // the best of the runs, each scene: wall clock and the browser's CPU time
  console.log('scene       first picture (wall ms, CPU ms)   full picture (wall ms, CPU ms)   programs');
  for (const n of [...new Set(rows.map(r => r.scene))]) {
    const rs = rows.filter(r => r.scene === n), m = k => Math.min(...rs.map(r => r[k]));
    console.log(`${n.padEnd(11)} ${String(Math.round(m('first'))).padStart(8)} ${String(m('cpu')).padStart(8)}             ` +
      `${String(Math.round(m('full'))).padStart(8)} ${String(m('cpufull')).padStart(8)}             ${rs[0].programs}`);
  }
}
done();
