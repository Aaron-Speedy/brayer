// demo.js: web/demo.c's page. Loads build/demo.wasm with brayer-webgl.js's
// imports and the two of its own (br_math, br_log), then either shows a
// scene in the page's canvas (index.html?scene=N; it draws only when
// brayer says a frame is needed), or, with ?test, draws every scene's test
// picture, measures frame times and sends both to web/test.mjs.
'use strict';
const SCENES = ['hello', 'spheres', 'features', 'refined', 'line', 'cad', 'game', 'studio', 'shaders'];
const MATH = [Math.sin, Math.cos, Math.tan, Math.asin, Math.acos, Math.atan, Math.atan2, Math.exp, Math.log, Math.log2,
  Math.log10, Math.pow, Math.cbrt, Math.hypot, Math.sinh, Math.cosh, Math.tanh, Math.expm1, Math.log1p, (a, b) => a % b, Math.sqrt];
const logs = [];
const q = new URLSearchParams(location.search);

async function load(canvas) {
  const gl = canvas.getContext('webgl2', brayerWebGL.attributes);
  if (!gl) throw new Error('no WebGL 2');
  let memory;
  const env = {
    ...brayerWebGL(gl, () => memory, q.has('debug') && (s => { logs.push(s); console.error(s); })),
    br_math: (op, x, y) => MATH[op](x, y),
    br_log: (p, n) => { const s = new TextDecoder().decode(new Uint8Array(memory.buffer, p, n)); logs.push(s); console.log('brayer:', s); },
  };
  const { instance } = await WebAssembly.instantiateStreaming(fetch('build/demo.wasm'), { env });
  memory = instance.exports.memory;
  instance.exports._initialize();
  return { x: instance.exports, gl, memory: () => memory };
}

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

async function test() {
  const W = 512, H = 320, N = 30;
  const out = { agent: navigator.userAgent, scenes: [] };
  const which = q.has('scenes') ? q.get('scenes').split(',').map(Number) : SCENES.map((_, i) => i);
  for (const s of which) {
    const canvas = document.createElement('canvas');
    canvas.width = W, canvas.height = H;
    document.body.append(canvas);
    const d = await load(canvas);
    out.renderer = renderer(d.gl);
    out.ext = ['EXT_color_buffer_float', 'EXT_clip_control', 'EXT_depth_clamp', 'EXT_texture_filter_anisotropic', 'WEBGL_multi_draw']
      .filter(n => d.gl.getExtension(n)).join(' ');
    const t0 = performance.now();
    if (!d.x.demo_start(s, W, H, 0)) throw new Error(`demo_start ${SCENES[s]} failed`);
    const p = d.x.demo_shot();
    const first = performance.now() - t0;   // the engine, the scene, the shaders, the first picture
    await fetch(`/shot?name=${SCENES[s]}`, { method: 'POST', body: new Uint8Array(d.memory().buffer, p, W * H * 4).slice() });
    // frame time: the best of five runs of N frames (each forced, the
    // last read back), a busy machine's noise mostly left out
    let ms = NaN;
    if (!q.has('nobench')) d.x.demo_bench(10), ms = Infinity;
    for (let k = 0; k < 5 && !q.has('nobench'); k++) {
      const t1 = performance.now();
      d.x.demo_bench(N);
      ms = Math.min(ms, (performance.now() - t1) / N);
    }
    out.scenes.push({ name: SCENES[s], ms, first });
    d.gl.getExtension('WEBGL_lose_context')?.loseContext();
    canvas.remove();
  }
  // the canvas path (to_framebuffer): the view's picture copied into the
  // canvas, sRGB encoded on the way, must be the picture read back
  const canvas = document.createElement('canvas');
  canvas.width = W, canvas.height = H;
  document.body.append(canvas);
  const d = await load(canvas);
  d.x.demo_start(0, W, H, 1);
  const view = new Uint8Array(d.memory().buffer, d.x.demo_shot(), W * H * 4).slice();
  const shown = new Uint8Array(W * H * 4);
  d.gl.bindFramebuffer(d.gl.FRAMEBUFFER, null);
  d.gl.readPixels(0, 0, W, H, d.gl.RGBA, d.gl.UNSIGNED_BYTE, shown);
  let worst = 0;
  for (let y = 0; y < H; y++)
    for (let x = 0; x < W * 4; x++)
      if (x % 4 !== 3) worst = Math.max(worst, Math.abs(view[y * W * 4 + x] - shown[(H - 1 - y) * W * 4 + x]));
  out.canvas_worst = worst;
  out.logs = logs;
  await fetch('/done', { method: 'POST', body: JSON.stringify(out) });
}

(q.has('test') ? test() : show(+(q.get('scene') || 0))).catch(e => {
  console.error(e);
  if (q.has('test')) fetch('/done', { method: 'POST', body: JSON.stringify({ error: String(e && e.stack || e), logs }) });
});
