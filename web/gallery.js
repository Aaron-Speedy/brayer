// gallery.js: web/index.html's page. Loads build/gallery.wasm (web/gallery.c)
// with brayer-webgl.js's imports, and owns what a page owns: the loop
// (requestAnimationFrame; brayer says when a frame is needed), the
// canvas's size (CSS size times the device's pixel ratio, capped by the
// quality tier), input (drag or one finger to orbit, a wheel or two
// fingers to zoom, a tap to pick), the quality tier (chosen, or stepped
// down when frames are slow, and always shown), labels over the picture,
// pictures for glTF models (decoded by the browser, filled in when they
// arrive), and a lost GPU context (restored by brayer, said meanwhile).
'use strict';
const SCENES = [
  { name: 'Pump station', hint: 'Tap pump P1 to start or stop it; tap anything to name it' },
  { name: 'Materials', hint: 'Paints (front) and metals (back), polished to rough, in a studio of soft boxes' },
  { name: 'Valve (glTF)', hint: 'A model fetched by the page; its picture decoded by the browser; its own animation' },
  { name: 'Material code', hint: 'Toon shading, an alarm glow, flow along pipes: a few lines of GLSL each' },
  { name: 'Assembly', hint: '3,000 CAD parts; tap one to outline it' },
];
const TIERS = [  // what each turns on is in gallery.c's tier_set
  { name: 'Low', dpr: 1, what: 'sun shadows (one cascade), 2x MSAA, 1 device pixel a CSS pixel' },
  { name: 'Medium', dpr: 1.5, what: 'shadows (two cascades), ambient occlusion, bloom, 2x MSAA' },
  { name: 'High', dpr: 2, what: 'shadows (three cascades), occlusion, bloom, 4x MSAA, still pictures refined' },
];
const NAMES = {
  0: ['', 'Tank T1', 'Tank T2', 'Pump P1', 'Pump P2 (tripped)', 'Pipe', 'Valve', 'Floor'],
  1: ['', 'Paint, roughness 0.06', 'Paint, 0.23', 'Paint, 0.40', 'Paint, 0.57', 'Paint, 0.74', 'Paint, 0.91',
      'Gold, roughness 0.06', 'Copper, 0.23', 'Steel, 0.40', 'Steel, 0.57', 'Silver, 0.74', 'Iron, 0.91', 'Gold torus, 0.15'],
};
const MATH = [Math.sin, Math.cos, Math.tan, Math.asin, Math.acos, Math.atan, Math.atan2, Math.exp, Math.log, Math.log2,
  Math.log10, Math.pow, Math.cbrt, Math.hypot, Math.sinh, Math.cosh, Math.tanh, Math.expm1, Math.log1p, (a, b) => a % b, Math.sqrt];
const q = new URLSearchParams(location.search);
const $ = s => document.querySelector(s);
const scene = Math.min(Math.max(+(q.get('scene') || 0), 0), SCENES.length - 1);
// what tests and screenshots read (web/shots.mjs)
const report = window.gallery = { ready: false, first: 0, frames: [], tier: '', error: '', images: 0, imagesDone: 0, logs: [] };

function status(s) { $('#status').textContent = s; $('#status').hidden = !s; }

async function main() {
  const nav = $('nav');
  SCENES.forEach((s, i) => {
    const a = document.createElement('a');
    a.href = `?scene=${i}${q.has('tier') ? '&tier=' + q.get('tier') : ''}`;
    a.textContent = s.name;
    if (i === scene) a.className = 'on';
    nav.append(a);
  });
  $('#hint').textContent = SCENES[scene].hint;
  const canvas = $('canvas');
  const gl = canvas.getContext('webgl2', brayerWebGL.attributes);
  if (!gl) throw new Error('This browser has no WebGL 2 (or it is turned off), which this page needs.');
  const t0 = performance.now();
  let memory, x;
  const logs = report.logs = [];
  const env = {
    ...brayerWebGL(gl, () => memory, { without: (q.get('without') || '').split(',').filter(Boolean) }),
    br_math: (op, a, b) => MATH[op](a, b),
    br_log: (p, n) => { const s = new TextDecoder().decode(new Uint8Array(memory.buffer, p, n)); logs.push(s); console.warn('brayer:', s); },
    gallery_image: (p, n) => decode(new Uint8Array(memory.buffer, p, n).slice()),
  };
  if (q.has('trace')) {   // each program's shaders (their #define lines) and when they were begun
    const progs = report.programs = [], src = new Map();
    const ss = env.br_gl_ShaderSource, lp = env.br_gl_LinkProgram, as = env.br_gl_AttachShader;
    const att = new Map();
    env.br_gl_ShaderSource = (s, n, ps, pl) => {
      const m = new DataView(memory.buffer);
      let t = '';
      for (let i = 0; i < n; i++)
        t += new TextDecoder().decode(new Uint8Array(memory.buffer, m.getUint32(ps + 4 * i, true), m.getInt32(pl + 4 * i, true)));
      src.set(s, t);
      return ss(s, n, ps, pl);
    };
    env.br_gl_AttachShader = (p, s) => { (att.get(p) || att.set(p, []).get(p)).push(s); return as(p, s); };
    const ge = env.br_gl_GetError;
    report.syncs = [];
    env.br_gl_GetError = () => { const a = performance.now(), r = ge(); report.syncs.push([Math.round(a - t0), Math.round(performance.now() - a), new Error().stack.split('\n').slice(2, 5).map(l => l.trim().split(' ')[1]).join('<')]); return r; };
    env.br_gl_LinkProgram = p => {
      const sh = (att.get(p) || []).map(s => src.get(s) || '');
      const defs = sh.map(t => (t.match(/^#define BR_[A-Z_]+ .*$/mg) || []).join(' ')).join(' | ');
      const body = sh.map(t => t.length).join('+');
      progs.push({ at: Math.round(performance.now() - t0), defs, bytes: body, ...(q.get('trace') === 'src' ? { src: sh } : {}) });
      return lp(p);
    };
  }
  // the model's bytes fetched while the module compiles
  const model = scene === 2 ? fetch('assets/valve.glb').then(r => r.arrayBuffer()) : null;
  const { instance } = await WebAssembly.instantiateStreaming(fetch('build/gallery.wasm'), { env });
  memory = instance.exports.memory;
  x = instance.exports;
  x._initialize();
  const marks = report.marks = { wasm: Math.round(performance.now() - t0) };

  // ---- size: CSS pixels times the device's ratio, capped by the tier
  const auto = !q.has('tier');
  let tier = auto ? (matchMedia('(pointer: coarse)').matches ? 1 : 2) : Math.max(0, Math.min(2, +q.get('tier')));
  let why = auto ? 'auto' : 'chosen';
  let cssW = canvas.clientWidth, cssH = canvas.clientHeight, dpr = devicePixelRatio;
  const scale = () => Math.min(dpr, TIERS[tier].dpr);
  const size = () => {
    const k = scale(), big = 4096;   // every WebGL 2 device takes 4096 (web3dsurvey.com)
    let w = Math.max(1, Math.round(cssW * k)), h = Math.max(1, Math.round(cssH * k));
    const over = Math.max(w, h) / big;
    if (over > 1) w = Math.round(w / over), h = Math.round(h / over);
    return [w, h];
  };
  let [w, h] = size();
  canvas.width = w, canvas.height = h;
  new ResizeObserver(() => { cssW = canvas.clientWidth; cssH = canvas.clientHeight; dpr = devicePixelRatio; }).observe(canvas);
  matchMedia(`(resolution: ${devicePixelRatio}dppx)`).addEventListener?.('change', () => { dpr = devicePixelRatio; });

  const renderer = (() => { const d = gl.getExtension('WEBGL_debug_renderer_info'); return gl.getParameter(d ? d.UNMASKED_RENDERER_WEBGL : gl.RENDERER); })();
  if (!x.g_start(scene, w, h, tier)) throw new Error(logs.join('\n') || 'brayer could not start');
  marks.start = Math.round(performance.now() - t0);
  const showTier = () => {
    report.tier = TIERS[tier].name;
    $('#tier').value = auto ? 'auto' : String(tier);
    $('#tiernote').textContent = `${TIERS[tier].name} (${why}): ${TIERS[tier].what}`;
  };
  $('#tier').addEventListener('change', ev => {
    const p = new URLSearchParams(location.search);
    if (ev.target.value === 'auto') p.delete('tier'); else p.set('tier', ev.target.value);
    location.search = p.toString();
  });
  showTier();

  // ---- glTF: the model's bytes fetched; its pictures decoded by the browser
  async function decode(bytes) {
    const job = report.images++;
    (async () => {
      const bmp = await createImageBitmap(new Blob([bytes]), { premultiplyAlpha: 'none', colorSpaceConversion: 'none' });
      const c = new OffscreenCanvas(bmp.width, bmp.height), g = c.getContext('2d');
      g.drawImage(bmp, 0, 0);
      const px = g.getImageData(0, 0, bmp.width, bmp.height).data;
      const p = x.g_buf(px.length);
      new Uint8Array(memory.buffer, p, px.length).set(px);
      x.g_image(job, p, bmp.width, bmp.height);
      report.imagesDone++;
    })().catch(e => console.warn('a picture could not be decoded:', e));
    return job;
  }
  let ready = 0;
  if (scene === 2) {
    const b = new Uint8Array(await model);
    const p = x.g_buf(b.length);
    new Uint8Array(memory.buffer, p, b.length).set(b);
    if (!x.g_gltf(p, b.length)) throw new Error('the model could not be loaded: ' + logs.join('; '));
  }

  // ---- a lost GPU context: brayer forgets, then rebuilds from its copies
  let lost = false;
  canvas.addEventListener('webglcontextlost', () => { lost = true; x.g_lost(); status('The GPU context was lost; waiting for the browser to restore it.'); });
  canvas.addEventListener('webglcontextrestored', () => {
    lost = false;
    if (x.g_restore()) { status(''); ready = 0; } else status('The GPU context could not be restored: reload the page.');
  });

  // ---- input: orbit, zoom, pick
  const ptrs = new Map();
  let downAt = null;
  const toView = (ev) => { const r = canvas.getBoundingClientRect(); return [(ev.clientX - r.left) * w / r.width, (ev.clientY - r.top) * h / r.height]; };
  canvas.addEventListener('pointerdown', ev => {
    canvas.setPointerCapture(ev.pointerId);
    ptrs.set(ev.pointerId, { x: ev.clientX, y: ev.clientY });
    downAt = ptrs.size === 1 ? { x: ev.clientX, y: ev.clientY, t: performance.now() } : null;
  });
  canvas.addEventListener('pointermove', ev => {
    const p = ptrs.get(ev.pointerId);
    if (!p) return;
    if (ptrs.size === 1) x.g_orbit((ev.clientX - p.x) * 0.008, (ev.clientY - p.y) * 0.008, 1);
    else if (ptrs.size === 2) {
      const [a, b] = [...ptrs.values()];
      const d0 = Math.hypot(a.x - b.x, a.y - b.y);
      p.x = ev.clientX, p.y = ev.clientY;
      const [c, d] = [...ptrs.values()];
      const d1 = Math.hypot(c.x - d.x, c.y - d.y);
      if (d0 > 0 && d1 > 0) x.g_orbit(0, 0, d0 / d1);
    }
    p.x = ev.clientX, p.y = ev.clientY;
  });
  const up = ev => {
    if (!ptrs.delete(ev.pointerId)) return;
    if (downAt && Math.hypot(ev.clientX - downAt.x, ev.clientY - downAt.y) < 8 && performance.now() - downAt.t < 500) {
      const [px, py] = toView(ev), u = x.g_pick(px, py);
      const names = NAMES[scene];
      $('#picked').textContent = u ? (names ? names[u] || `part ${u}` : `part ${u}`) : '';
      if (u) x.g_tap(u);
    }
    downAt = null;
  };
  canvas.addEventListener('pointerup', up);
  canvas.addEventListener('pointercancel', up);
  canvas.addEventListener('wheel', ev => { ev.preventDefault(); x.g_orbit(0, 0, Math.pow(0.9, -ev.deltaY / 100)); }, { passive: false });

  // ---- labels (the pump station's): placed where brayer projects them
  const labels = scene === 0 ? ['T1', 'T2', 'P1', 'P2'].map(n => {
    const d = document.createElement('div');
    d.className = 'label';
    $('#labels').append(d);
    return { n, d };
  }) : [];
  const place = () => {
    const f = new Float32Array(memory.buffer, x.g_labels(), labels.length * 4), k = cssW / w;
    labels.forEach((l, i) => {
      const [lx, ly, lz, val] = f.subarray(i * 4, i * 4 + 4);
      l.d.hidden = lz <= 0;
      l.d.style.transform = `translate(${(lx * k).toFixed(1)}px, ${(ly * k).toFixed(1)}px) translate(-50%, -100%)`;
      l.d.textContent = i < 2 ? `${l.n} ${(val * 100).toFixed(0)}%` : i === 2 ? `${l.n} ${val ? 'running' : 'stopped'}` : `${l.n} TRIPPED`;
      l.d.classList.toggle('alarm', i === 3);
    });
  };

  // ---- the loop
  let last = 0, slow = [], warmT = 0;
  const frame = (ms) => {
    requestAnimationFrame(frame);
    if (lost) return;
    const [nw, nh] = size();
    if (nw !== w || nh !== h) { w = nw, h = nh; canvas.width = w, canvas.height = h; x.g_resize(w, h); }
    if (!ready) {
      if (!warmT) { warmT = performance.now(); marks.warm0 = Math.round(warmT - t0); }
      ready = x.g_warm();
      if (ready && !report.warm) report.warm = performance.now() - t0;
      // while the programs compile, brayer draws a preview (simple
      // shading, no effects) once its own few are built
      status(ready || report.first ? '' : 'Compiling shaders…');
      $('#preview').hidden = ready || !report.first;
    }
    const t = ms / 1000;
    if (q.has('turn')) x.g_orbit(0.003, 0, 1);   // a turntable (and every frame drawn: for measuring)
    if (ready && x.g_wake() > t) { last = 0; return; }
    if (!x.g_frame(t)) return;
    if (!report.first) { report.first = performance.now() - t0; report.ready = true; }
    if (ready && !report.full) report.full = performance.now() - t0;
    place();
    if (!ready) return;   // (preview frames are not timed)
    // frame times while drawing every frame; slow ones step the tier down
    if (last) {
      const dt = ms - last;
      report.frames.push(dt);
      if (report.frames.length > 600) report.frames.shift();
      slow.push(dt);
      if (slow.length === 90) {
        const med = slow.slice().sort((a, b) => a - b)[45];
        if (auto && tier > 0 && med > 22 && performance.now() - t0 > 3000) {
          tier--;
          why = `auto: frames took ${med.toFixed(0)} ms at ${TIERS[tier + 1].name}`;
          x.g_tier(tier);
          showTier();
          ready = 0;
        }
        slow = [];
      }
    }
    last = ms;
  };
  requestAnimationFrame(frame);
  setInterval(() => {
    const st = new Float64Array(memory.buffer, x.g_stats(), 4), fr = report.frames.slice(-60).sort((a, b) => a - b);
    const med = fr.length ? fr[fr.length >> 1] : 0;
    $('#stats').textContent = `${renderer} · ${w}×${h} · ${med ? med.toFixed(1) + ' ms a frame · ' : 'idle · '}` +
      `${st[0]} draw calls · ${(st[1] / 1e3).toFixed(0)}k triangles · first picture ${(report.first / 1000).toFixed(2)} s`;
  }, 500);
}

// ?report (web/test.mjs): each scene in turn, once its first picture is
// drawn and its pictures are in, says how it went; then the next
async function selftest() {
  const t0 = performance.now();
  while (!report.error && !(report.ready && report.imagesDone >= report.images && report.frames.length >= 10) &&
         performance.now() - t0 < 60000) await new Promise(r => setTimeout(r, 100));
  await fetch('/gallery', { method: 'POST', body: JSON.stringify({ scene, name: SCENES[scene].name, error: report.error,
    ready: report.ready, first: report.first, full: report.full, frames: report.frames.length, logs: report.logs, tier: report.tier }) });
  if (scene + 1 < SCENES.length) location.search = `?scene=${scene + 1}&report&turn`;
  else fetch('/done', { method: 'POST', body: '{}' });
}

main().catch(e => { report.error = String(e && e.message || e); status(report.error); console.error(e); });
if (q.has('report')) selftest();
