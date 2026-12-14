// test.mjs: brayer in browsers. Serves web/ on 127.0.0.1, opens
// test.html?test in headless Chromium and Firefox, takes each scene's
// picture (web/demo.c, drawn through WebGL 2) and compares it with the
// native golden (tests/golden/NAME.png: the mean absolute difference per
// channel and the share of pixels off by more than 24, as tests/render.c
// does), and prints frame times. Pictures and differences land in
// .work/web/BROWSER-NAME.png and .diff.png.
//   node web/test.mjs [chromium] [firefox]      (after sh web/build.sh)
//   CHROMIUM=path FIREFOX=path; CHROMIUM_GL=swiftshader for a CPU WebGL;
//   SCENES=0,7 (some, by number); NOBENCH=1 (pictures only); TIMEOUT=seconds (180); DEBUG=1 (GL errors
//   by import, the browser's WebGL messages)
import http from 'node:http';
import { spawn } from 'node:child_process';
import { readFileSync, writeFileSync, mkdirSync, rmSync } from 'node:fs';
import zlib from 'node:zlib';
import path from 'node:path';

const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
const work = path.join(root, '.work/web');
mkdirSync(work, { recursive: true });
const W = 512, H = 320;
const TOL = { hello: [1.5, 0.005], spheres: [1.5, 0.005] };   // others: 1.5, 0.01 (tests/render.c)
let fails = 0, checks = 0;
const ok = (c, msg) => { checks++; if (!c) { fails++; console.log('FAIL ' + msg); } };

// ---- PNG: decode 8-bit RGB/RGBA, non-interlaced; encode RGBA
function unpng(b) {
  let p = 8, w = 0, h = 0, ct = 0;
  const idat = [];
  while (p < b.length) {
    const n = b.readUInt32BE(p), type = b.toString('latin1', p + 4, p + 8), d = b.subarray(p + 8, p + 8 + n);
    if (type === 'IHDR') w = d.readUInt32BE(0), h = d.readUInt32BE(4), ct = d[9];
    if (type === 'IDAT') idat.push(d);
    p += 12 + n;
  }
  const raw = zlib.inflateSync(Buffer.concat(idat)), bpp = ct === 6 ? 4 : 3, row = w * bpp;
  const px = Buffer.alloc(w * h * 4), prev = Buffer.alloc(row), cur = Buffer.alloc(row);
  for (let y = 0; y < h; y++) {
    const f = raw[y * (row + 1)];
    for (let x = 0; x < row; x++) {
      const v = raw[y * (row + 1) + 1 + x], a = x >= bpp ? cur[x - bpp] : 0, u = prev[x], c = x >= bpp ? prev[x - bpp] : 0;
      const pa = Math.abs(u - c), pb = Math.abs(a - c), pc = Math.abs(a + u - 2 * c);
      cur[x] = (v + [0, a, u, (a + u) >> 1, pa <= pb && pa <= pc ? a : pb <= pc ? u : c][f]) & 255;
    }
    for (let x = 0; x < w; x++) for (let k = 0; k < 4; k++) px[(y * w + x) * 4 + k] = k < bpp ? cur[x * bpp + k] : 255;
    cur.copy(prev);
  }
  return { w, h, px };
}
function png(w, h, px) {
  const chunk = (t, d) => {
    const b = Buffer.alloc(12 + d.length);
    b.writeUInt32BE(d.length, 0); b.write(t, 4, 'latin1'); d.copy(b, 8);
    b.writeUInt32BE(zlib.crc32(b.subarray(4, 8 + d.length)), 8 + d.length);
    return b;
  };
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(w, 0); ihdr.writeUInt32BE(h, 4); ihdr[8] = 8; ihdr[9] = 6;
  const raw = Buffer.alloc(h * (w * 4 + 1));
  for (let y = 0; y < h; y++) Buffer.from(px.buffer, px.byteOffset + y * w * 4, w * 4).copy(raw, y * (w * 4 + 1) + 1);
  return Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', ihdr), chunk('IDAT', zlib.deflateSync(raw)), chunk('IEND', Buffer.alloc(0))]);
}

function compare(browser, name, px) {
  const g = unpng(readFileSync(path.join(root, 'tests/golden', name.replace(/~.*/, '') + '.png')));
  writeFileSync(path.join(work, `${browser}-${name}.png`), png(W, H, px));
  const diff = Buffer.alloc(W * H * 4);
  let sum = 0, off = 0;
  for (let i = 0; i < W * H; i++) {
    let worst = 0;
    for (let k = 0; k < 3; k++) { const d = Math.abs(px[i * 4 + k] - g.px[i * 4 + k]); sum += d; worst = Math.max(worst, d); }
    off += worst > 24;
    diff.fill(Math.min(255, worst * 4), i * 4, i * 4 + 3);
    diff[i * 4 + 3] = 255;
  }
  writeFileSync(path.join(work, `${browser}-${name}.diff.png`), png(W, H, diff));
  const mean = sum / (W * H * 3), share = off / (W * H), [mt, st] = TOL[name] || [1.5, 0.01];
  ok(g.w === W && g.h === H && mean <= mt && share <= st,
     `${browser} ${name}: differs from the native golden (mean ${mean.toFixed(3)} > ${mt} or share ${(share * 100).toFixed(4)}% > ${st * 100}%)`);
  return { mean, share };
}

// ---- the server: web/'s files; the page's pictures and its report
let current = null;
const types = { '.html': 'text/html', '.js': 'text/javascript', '.wasm': 'application/wasm', '.glb': 'model/gltf-binary' };
const server = http.createServer((req, res) => {
  const u = new URL(req.url, 'http://x');
  if (req.method === 'POST') {
    const parts = [];
    req.on('data', d => parts.push(d));
    req.on('end', () => {
      const body = Buffer.concat(parts);
      if (u.pathname === '/shot') current.shots[u.searchParams.get('name')] = body;
      if (u.pathname === '/gallery') current.gallery.push(JSON.parse(body.toString()));
      if (u.pathname === '/done') current.done(JSON.parse(body.toString()));
      res.end();
    });
    return;
  }
  const f = path.join(root, 'web', path.normalize(u.pathname === '/' ? '/index.html' : u.pathname));
  try {
    const b = readFileSync(f);
    res.writeHead(200, { 'content-type': types[path.extname(f)] || 'application/octet-stream' });
    res.end(b);
  } catch { res.writeHead(404); res.end(); }
});
await new Promise(r => server.listen(0, '127.0.0.1', r));
const url = `http://127.0.0.1:${server.address().port}/test.html?test${process.env.DEBUG ? '&debug' : ''}${process.env.SCENES ? '&scenes=' + process.env.SCENES : ''}${process.env.NOBENCH ? '&nobench' : ''}${process.env.WITHOUT ? '&without=' + process.env.WITHOUT : ''}${process.env.QUERY ? '&' + process.env.QUERY : ''}`;

function launch(browser, url) {
  const prof = path.join(work, 'profile-' + browser);
  rmSync(prof, { recursive: true, force: true });
  mkdirSync(prof, { recursive: true });
  if (browser === 'firefox') {
    writeFileSync(path.join(prof, 'user.js'), 'user_pref("webgl.force-enabled", true);\n' +
      'user_pref("webgl.disable-fail-if-major-performance-caveat", true);\nuser_pref("browser.shell.checkDefaultBrowser", false);\n');
    return spawn(process.env.FIREFOX || 'firefox', ['--headless', '--no-remote', '--profile', prof, url], { stdio: 'ignore', detached: true });
  }
  const gl = process.env.CHROMIUM_GL === 'swiftshader' ? ['--use-angle=swiftshader', '--enable-unsafe-swiftshader']
                                                        : ['--use-angle=gl', '--enable-gpu', '--ignore-gpu-blocklist'];
  gl.push('--disable-gpu-vsync', '--disable-frame-rate-limit');
  const p = spawn(process.env.CHROMIUM || 'chromium', ['--headless=new', `--user-data-dir=${prof}`, '--no-first-run',
    '--no-default-browser-check', ...gl, ...(process.env.DEBUG ? ['--enable-logging=stderr'] : []), url],
    { stdio: ['ignore', 'ignore', process.env.DEBUG ? 'pipe' : 'ignore'], detached: true });
  if (process.env.DEBUG) p.stderr.on('data', d => String(d).split('\n').filter(l => /WebGL|CONSOLE|GL_/.test(l)).forEach(l => console.log('  ' + l.slice(0, 300))));
  return p;
}

const browsers = process.argv.slice(2).length ? process.argv.slice(2) : ['chromium', 'firefox'];
if (process.env.BENCH) {   // the draw-call cost, multi-draw on and off (no checks)
  for (const b of browsers) {
    const r = await new Promise(resolve => {
      current = { shots: {}, done: resolve, gallery: [] };
      current.proc = launch(b, url.replace('?test', '?bench'));
      setTimeout(() => resolve({ error: 'no report' }), 300e3);
    });
    try { process.kill(-current.proc.pid, 'SIGKILL'); } catch {}
    for (const p of r.parts || []) console.log(`${b}: 2,000 parts, multi-draw ${p.multi ? 'on ' : 'off'}: ${p.ms.toFixed(2)} ms a frame (read back each), submitting ${p.sub.toFixed(2)} ms, ${p.calls} calls for ${p.commands} commands`);
    if (r.error) console.log(`${b}: ${r.error}`);
  }
  server.close();
  process.exit(0);
}
for (const b of browsers) {
  const report = await new Promise(resolve => {
    current = { shots: {}, done: resolve, gallery: [] };
    const p = launch(b, url);
    current.proc = p;
    p.on('error', e => resolve({ error: `${b}: ${e.message}` }));
    const secs = +(process.env.TIMEOUT || 180);
    setTimeout(() => resolve({ error: `${b}: no report in ${secs} s` }), secs * 1000);
  });
  try { process.kill(-current.proc.pid, 'SIGKILL'); } catch {}
  console.log(`${b}: ${report.renderer || '?'}${report.ext ? '; ' + report.ext : ''}`);
  if (report.error) { ok(false, report.error); (report.logs || []).forEach(l => console.log('  brayer: ' + l)); continue; }
  for (const s of report.scenes) {
    const px = current.shots[s.name];
    const d = px && px.length === W * H * 4 ? compare(b, s.name, px) : (ok(false, `${b} ${s.name}: no picture`), { mean: NaN, share: NaN });
    console.log(`  ${s.name.padEnd(9)} mean ${d.mean.toFixed(3)}, off ${(d.share * 100).toFixed(4)}%   ${s.ms == null ? "" : s.ms.toFixed(2) + " ms a frame, "}first picture ${s.first.toFixed(0)} ms, ${s.calls} calls for ${s.commands} commands`);
  }
  // the variants: multi-draw off, the bare context, no float pictures, a lost context
  for (const v of report.variants || []) {
    if (v.kind === 'nomulti') {
      ok(v.worst === 0, `${b} ${v.name}: multi-draw on and off differ by ${v.worst}`);
      console.log(`  ${v.name.padEnd(9)} without WEBGL_multi_draw: ${v.calls} calls, worst difference ${v.worst}`);
    } else if (v.kind === 'bare') {
      const px = current.shots[v.name + '~bare'];
      const d = px ? compare(b, v.name + '~bare', px) : (ok(false, `${b} ${v.name}: no picture on the bare context`), { mean: NaN });
      console.log(`  ${v.name.padEnd(9)} bare (no clip control, depth clamp, multi-draw or parallel compiles): mean ${d.mean.toFixed(3)}`);
    } else if (v.kind === 'half') {
      if (v.half) {
        const px = current.shots['features~half'];
        const d = px ? compare(b, 'features~half', px) : (ok(false, `${b}: no picture with half-float targets`), { mean: NaN });
        console.log(`  features  half-float targets (no EXT_color_buffer_float): mean ${d.mean.toFixed(3)}`);
      } else {
        ok(!v.ok && v.said.some(l => /color buffer float/.test(l)), `${b}: without float targets the failure is not stated`);
        console.log(`  features  no float or half-float targets: stated, "${v.said[0]}"`);
      }
    } else if (v.kind === 'lost') {
      ok(v.back === 1 && v.drewLost === 0 && v.worst === 0, `${b} ${v.name}: lost context: restored ${v.back}, drew while lost ${v.drewLost}, worst ${v.worst}`);
      console.log(`  ${v.name.padEnd(9)} context lost and restored: worst difference ${v.worst}`);
    }
  }
  const want = process.env.SCENES ? process.env.SCENES.split(',').length : 9;
  ok(report.scenes.length === want, `${b}: ${report.scenes.length} of ${want} scenes`);
  ok(report.canvas_worst <= 1, `${b}: the canvas differs from the view's picture by ${report.canvas_worst}`);
  console.log(`  canvas (to_framebuffer) against the view: worst ${report.canvas_worst} of 255`);
  ok(report.logs.length === 0, `${b}: brayer's diagnostics: ${report.logs.join(' | ')}`);
  // the gallery (index.html): each scene starts, draws and moves, its
  // model's pictures arrive, and brayer says nothing
  if (process.env.SCENES) continue;
  const gal = await new Promise(resolve => {
    current = { shots: {}, done: resolve, gallery: [] };
    const p = launch(b, url.replace(/test\.html\?test.*/, 'index.html?scene=0&report&turn'));
    current.proc = p;
    p.on('error', e => resolve({ error: e.message }));
    setTimeout(() => resolve({ error: 'gallery: no report in time' }), (+(process.env.TIMEOUT || 180)) * 1000);
  });
  try { process.kill(-current.proc.pid, 'SIGKILL'); } catch {}
  ok(!gal.error, `${b}: ${gal.error}`);
  for (const g of current.gallery) {
    ok(!g.error && g.ready && g.full >= g.first && g.frames >= 10 && g.logs.length === 0,
       `${b} gallery ${g.name}: ${g.error || ''} ready ${g.ready}, ${g.frames} frames, ${g.logs.join(' | ')}`);
    console.log(`  gallery: ${g.name.padEnd(14)} first picture ${(g.first / 1000).toFixed(2)} s` +
      `${g.full > g.first ? ` (a preview; the full one at ${(g.full / 1000).toFixed(2)} s)` : ''} at ${g.tier}${g.error ? ', ' + g.error : ''}`);
  }
  ok(current.gallery.length === 5, `${b}: gallery: ${current.gallery.length} of 5 scenes`);
}
server.close();
console.log(`web: ${checks} checks, ${fails} failed`);
process.exit(fails ? 1 : 0);
