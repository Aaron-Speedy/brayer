// demo.js: web/demo.c's page. Loads build/demo.wasm with brayer-webgl.js's
// imports and three of its own (br_math, br_log, br_clock), then either shows a
// scene in the page's canvas (test.html?scene=N; it draws only when
// brayer says a frame is needed), or, with ?test, draws every scene's test
// picture, measures frame times and sends both to web/test.mjs.
'use strict';
const SCENES = ['hello', 'spheres', 'features', 'refined', 'line', 'cad', 'game', 'studio', 'shaders'];
const MATH = [Math.sin, Math.cos, Math.tan, Math.asin, Math.acos, Math.atan, Math.atan2, Math.exp, Math.log, Math.log2,
  Math.log10, Math.pow, Math.cbrt, Math.hypot, Math.sinh, Math.cosh, Math.tanh, Math.expm1, Math.log1p, (a, b) => a % b, Math.sqrt];
const logs = [];
const q = new URLSearchParams(location.search);

async function load(canvas, without) {
  const gl = canvas.getContext('webgl2', brayerWebGL.attributes);
  if (!gl) throw new Error('no WebGL 2');
  let memory;
  const env = {
    ...brayerWebGL(gl, () => memory, { debug: q.has('debug') && (s => { logs.push(s); console.error(s); }),
                                       without: without || (q.get('without') || '').split(',').filter(Boolean) }),
    br_math: (op, x, y) => MATH[op](x, y),
    br_clock: () => performance.now() / 1000,
    br_log: (p, n) => { const s = new TextDecoder().decode(new Uint8Array(memory.buffer, p, n)); logs.push(s); console.log('brayer:', s); },
  };
  const { instance } = await WebAssembly.instantiateStreaming(fetch('build/demo.wasm'), { env });
  memory = instance.exports.memory;
  instance.exports._initialize();
  return { x: instance.exports, gl, memory: () => memory };
}

const nextFrame = () => new Promise(r => setTimeout(r, 4));   // (polled, not drawn: a timer, which runs in a hidden page too)

function renderer(gl) {
  const d = gl.getExtension('WEBGL_debug_renderer_info');
  return gl.getParameter(d ? d.UNMASKED_RENDERER_WEBGL : gl.RENDERER);
}

async function show(n) {
  const canvas = document.querySelector('canvas');
  const size = () => [Math.round(canvas.clientWidth * devicePixelRatio), Math.round(canvas.clientHeight * devicePixelRatio)];
  let [w, h] = size();
  canvas.width = w, canvas.height = h;
  const d = await load(canvas);
  document.querySelector('#info').textContent = `${SCENES[n]} on ${renderer(d.gl)}`;
  if (!d.x.demo_start(n, w, h, 1)) throw new Error('demo_start failed');
  const frame = () => {
    const [nw, nh] = size();
    if (nw !== w || nh !== h) { w = nw, h = nh; canvas.width = w, canvas.height = h; d.x.demo_resize(w, h); }
    const now = performance.now() / 1000;
    if (d.x.demo_wake() <= now || canvas.width !== w) d.x.demo_frame(now);
    requestAnimationFrame(frame);
  };
  requestAnimationFrame(frame);
}

// A scene's test picture in a canvas of its own: the time from the
// engine's making to the picture read (programs begun together by
// br_view_warm, polled each frame, unless nowarm), and the picture.
const W = 512, H = 320;
async function picture(s, without) {
  const canvas = document.createElement('canvas');
  canvas.width = W, canvas.height = H;
  document.body.append(canvas);
  const d = await load(canvas, without);
  const t0 = performance.now();
  if (!d.x.demo_start(s, W, H, 0) || !d.x.demo_gpu()) return { d, canvas, px: null };
  if (!q.has('nowarm')) while (!d.x.demo_warm()) await nextFrame();
  const at = d.x.demo_shot();  // first: the read may grow memory and detach the old buffer
  const px = new Uint8Array(d.memory().buffer, at, W * H * 4).slice();
  return { d, canvas, px, first: performance.now() - t0 };
}
const drop = p => { p.d.gl.getExtension('WEBGL_lose_context')?.loseContext(); p.canvas.remove(); };
const worst = (a, b) => { let w = 0; for (let i = 0; i < a.length; i++) if ((i & 3) !== 3) w = Math.max(w, Math.abs(a[i] - b[i])); return w; };
const shot = (name, px) => fetch(`/shot?name=${name}`, { method: 'POST', body: px });
const event = (target, name) => new Promise(r => target.addEventListener(name, r, { once: true }));

async function test() {
  const N = 30;
  const out = { agent: navigator.userAgent, scenes: [], variants: [] };
  const which = q.has('scenes') ? q.get('scenes').split(',').map(Number) : SCENES.map((_, i) => i);
  const shots = {};
  for (const s of which) {
    const p = await picture(s);
    out.renderer = renderer(p.d.gl);
    out.ext = ['EXT_color_buffer_float', 'EXT_color_buffer_half_float', 'EXT_clip_control', 'EXT_depth_clamp',
      'EXT_texture_filter_anisotropic', 'WEBGL_multi_draw', 'KHR_parallel_shader_compile'].filter(n => p.d.gl.getExtension(n)).join(' ');
    if (!p.px) throw new Error(`demo_start ${SCENES[s]} failed`);
    shots[s] = p.px;
    await shot(SCENES[s], p.px);
    // frame time: the best of five runs of N frames (each forced, the
    // last read back), a busy machine's noise mostly left out
    let ms = NaN;
    if (!q.has('nobench')) p.d.x.demo_bench(10), ms = Infinity;
    for (let k = 0; k < 5 && !q.has('nobench'); k++) {
      const t1 = performance.now();
      p.d.x.demo_bench(N);
      ms = Math.min(ms, (performance.now() - t1) / N);
    }
    out.scenes.push({ name: SCENES[s], ms, first: p.first, calls: p.d.x.demo_calls(), commands: p.d.x.demo_commands() });
    drop(p);
  }
  const has = (name) => which.includes(SCENES.indexOf(name));
  // WEBGL_multi_draw off: a draw call a command, the same picture to the bit
  for (const name of ['line', 'cad', 'game', 'shaders'].filter(has)) {
    const s = SCENES.indexOf(name), p = await picture(s, ['WEBGL_multi_draw']);
    out.variants.push({ kind: 'nomulti', name, worst: p.px ? worst(p.px, shots[s]) : 999, calls: p.d.x.demo_calls() });
    drop(p);
  }
  // the reduced context: no clip control, depth clamp, anisotropy,
  // multi-draw or parallel compiles (the pictures against the goldens)
  const bare = ['EXT_clip_control', 'EXT_depth_clamp', 'WEBGL_multi_draw', 'KHR_parallel_shader_compile'];   // (anisotropy, 99.5%, changes filtering, not correctness)
  for (const name of ['features', 'studio', 'shaders'].filter(has)) {
    const p = await picture(SCENES.indexOf(name), bare);
    if (p.px) await shot(name + '~bare', p.px);
    out.variants.push({ kind: 'bare', name, ok: !!p.px });
    drop(p);
  }
  // no float pictures: half-float ones where the browser has them, else
  // a stated failure (brayer's diagnostic), never a silent one
  {
    const n0 = logs.length, p = await picture(SCENES.indexOf('features'), ['EXT_color_buffer_float']);
    const half = !!p.d.gl.getExtension('EXT_color_buffer_half_float');
    if (p.px) await shot('features~half', p.px);
    out.variants.push({ kind: 'half', name: 'features', half, ok: !!p.px, said: logs.slice(n0) });
    logs.length = n0;
    drop(p);
  }
  // a lost context, restored: the same picture to the bit
  for (const name of ['features', 'studio', 'shaders'].filter(has)) {
    const s = SCENES.indexOf(name), p = await picture(s);
    const lc = p.d.gl.getExtension('WEBGL_lose_context');
    let lost = event(p.canvas, 'webglcontextlost');
    lc.loseContext();
    await lost;
    await nextFrame();   // (Chromium allows restoring only after the lost event's dispatch has finished)
    p.d.x.demo_lost();
    const drewLost = p.d.x.demo_draw();
    const restored = event(p.canvas, 'webglcontextrestored');
    lc.restoreContext();
    await restored;
    const back = p.d.x.demo_restore();
    const at = back ? p.d.x.demo_shot() : 0;
    const px = back ? new Uint8Array(p.d.memory().buffer, at, W * H * 4).slice() : null;
    out.variants.push({ kind: 'lost', name, back, drewLost, worst: px ? worst(px, shots[s]) : 999 });
    drop(p);
  }
  // the canvas path (to_framebuffer): the view's picture copied into the
  // canvas, sRGB encoded on the way, must be the picture read back
  const canvas = document.createElement('canvas');
  canvas.width = W, canvas.height = H;
  document.body.append(canvas);
  const d = await load(canvas);
  d.x.demo_start(0, W, H, 1);
  const at = d.x.demo_shot();
  const view = new Uint8Array(d.memory().buffer, at, W * H * 4).slice();
  const shown = new Uint8Array(W * H * 4);
  d.gl.bindFramebuffer(d.gl.FRAMEBUFFER, null);
  d.gl.readPixels(0, 0, W, H, d.gl.RGBA, d.gl.UNSIGNED_BYTE, shown);
  let w = 0;
  for (let y = 0; y < H; y++)
    for (let x = 0; x < W * 4; x++)
      if (x % 4 !== 3) w = Math.max(w, Math.abs(view[y * W * 4 + x] - shown[(H - 1 - y) * W * 4 + x]));
  out.canvas_worst = w;
  out.logs = logs;
  await fetch('/done', { method: 'POST', body: JSON.stringify(out) });
}

// ?bench: the draw-call cost (web/test.mjs BENCH=1): 2,000 parts, each a
// mesh of its own, with WEBGL_multi_draw and without; and each scene's
// first picture with its programs begun together (br_view_warm) and
// without (each compiled when first drawn)
async function bench() {
  const out = { parts: [], first: [] };
  for (const without of [[], ['WEBGL_multi_draw']]) {
    const p = await picture(9, without);
    p.d.x.demo_bench(10);
    let ms = Infinity, sub = Infinity;
    for (let k = 0; k < 5; k++) {
      const t = performance.now();
      for (let i = 0; i < 20; i++) { p.d.x.demo_bench(1); sub = Math.min(sub, p.d.x.demo_submit_ms()); }
      ms = Math.min(ms, (performance.now() - t) / 20);
    }
    out.parts.push({ multi: !without.length, ms, sub, calls: p.d.x.demo_calls(), commands: p.d.x.demo_commands() });
    drop(p);
  }
  await fetch('/done', { method: 'POST', body: JSON.stringify(out) });
}

(q.has('bench') ? bench() : q.has('test') ? test() : show(+(q.get('scene') || 0))).catch(e => {
  console.error(e);
  if (q.has('test')) fetch('/done', { method: 'POST', body: JSON.stringify({ error: String(e && e.stack || e), logs }) });
});
