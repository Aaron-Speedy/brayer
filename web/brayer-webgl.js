// brayer-webgl.js: the GL functions of brayer's wasm build (BRAYER_WEB), over
// a WebGL 2 context. docs/backend.md lists the imports; this file is the
// whole of what a page needs to give brayer a GPU.
//
//   const gl = canvas.getContext('webgl2', brayerWebGL.attributes);
//   let mem;
//   const env = { ...brayerWebGL(gl, () => mem), /* the program's own */ };
//   const { instance } = await WebAssembly.instantiateStreaming(fetch('app.wasm'), { env });
//   mem = instance.exports.memory;
//
// debug (optional): a function, given a line for the first GL error each
// import causes (a getError after every call: slow, for finding faults).
//
// Brayer calls OpenGL 4.5's direct-state-access functions (glCreateTextures,
// glTextureStorage2D, glNamedBufferSubData) in its GLES3 profile too; each
// import here does the same with WebGL's bind-to-edit calls, leaving the
// bindings brayer relies on as they were: edits go through a texture unit
// of their own and the copy-write buffer target, and the framebuffer,
// program and vertex array bound before are bound again after. GL names
// are small integers, indexes into one table of WebGL objects.
//
// options (optional): { debug, without } — debug as below; without: names
// of extensions to act as if absent (to test the fallbacks). A function
// alone is taken as debug.
//
// Needs EXT_color_buffer_float or EXT_color_buffer_half_float (pictures in
// 16-bit floats; 99.97% of WebGL 2 browsers, web3dsurvey.com, Dec 2026):
// without both, brayer is told the context is too old and draws nothing
// (its BR_D_GL diagnostic says why). Uses when present: EXT_clip_control
// (else brayer maps depth in its vertex shaders), EXT_depth_clamp (else
// shadow casters before a cascade's near plane are flattened onto it),
// WEBGL_multi_draw (else a draw call a command), KHR_parallel_shader_compile
// (else br_view_warm's programs are waited for), EXT_texture_filter_anisotropic.
// A lost context is handled: see the listeners below.
'use strict';
(function () {
function brayerWebGL(gl, memory, options) {
  const opt = typeof options === 'function' ? { debug: options } : options || {};
  const debug = opt.debug, without = new Set(opt.without || []);
  const get = n => (without.has(n) ? null : gl.getExtension(n));
  // the extensions (asked again for a restored context, whose old
  // extension objects are dead); half-float pictures where float ones are
  // not renderable (brayer renders to 16-bit floats only)
  let ext, maxAniso, EDIT;
  const exts = () => {
    ext = {
      float: get('EXT_color_buffer_float') || get('EXT_color_buffer_half_float'),
      clip: get('EXT_clip_control'),
      clamp: get('EXT_depth_clamp'),
      aniso: get('EXT_texture_filter_anisotropic'),
      multi: get('WEBGL_multi_draw'),
      parallel: get('KHR_parallel_shader_compile'),
    };
    maxAniso = ext.aniso ? gl.getParameter(ext.aniso.MAX_TEXTURE_MAX_ANISOTROPY_EXT) : 1;
    EDIT = gl.getParameter(gl.MAX_COMBINED_TEXTURE_IMAGE_UNITS) - 1;   // the unit edits bind on
  };
  exts();
  const T2D = 0x0DE1, TARR = 0x8C1A, T3D = 0x806F, TCUBE = 0x8513, FACE0 = 0x8515;
  const FB = 0x8D40, READ = 0x8CA8, DRAW = 0x8CA9, COPY_READ = 0x8F36, COPY_WRITE = 0x8F37;

  // the name table: GL name -> {o: the WebGL object, ...}
  const names = [null];
  const sampleCounts = {};   // renderbuffer formats: the sample counts the browser takes
  const make = o => { names.push({ o }); return names.length - 1; };
  const obj = n => (n && names[n] ? names[n].o : null);
  const drop = n => { if (n && names[n]) names[n] = null; };

  // wasm memory, views remade after it grows
  let buf = null, u8, i32, u32, f32;
  const heap = () => {
    const b = memory().buffer;
    if (b !== buf) { buf = b; u8 = new Uint8Array(b); i32 = new Int32Array(b); u32 = new Uint32Array(b); f32 = new Float32Array(b); }
  };
  const dec = new TextDecoder();
  const cstr = (p, n) => {
    heap();
    let e = p;
    if (n < 0) while (u8[e]) e++; else e = p + n;
    return dec.decode(u8.subarray(p, e));
  };
  const putint = (p, v) => { heap(); i32[p >> 2] = v; };
  const gen = (n, p, f) => { for (let i = 0; i < n; i++) putint(p + 4 * i, make(f())); };
  const del = (n, p, f) => { heap(); for (let i = 0; i < n; i++) { const k = u32[(p >> 2) + i]; if (obj(k)) f(obj(k)); drop(k); } };

  // what brayer has bound, put back after an edit
  let prog = 0, vao = 0, readfb = 0, drawfb = 0, err = 0;
  const onDraw = f => { gl.bindFramebuffer(DRAW, obj(f)); };
  const backDraw = () => { gl.bindFramebuffer(DRAW, obj(drawfb)); };
  const tex = t => { gl.activeTexture(gl.TEXTURE0 + EDIT); gl.bindTexture(names[t].t, names[t].o); return names[t].t; };
  // pixel data: a view from the pointer to the end of memory, of the
  // type's kind (WebGL reads or writes as many as the call needs)
  const kinds = { 0x1406: Float32Array, 0x1405: Uint32Array, 0x140B: Uint16Array };
  const comps = { 0x1908: 4, 0x8D99: 4, 0x1907: 3, 0x8D98: 3, 0x8227: 2, 0x8228: 2, 0x1903: 1, 0x8D94: 1, 0x1902: 1 };
  const pixels = (p, type) => { if (!p) return null; heap(); return new (kinds[type] || Uint8Array)(buf, p); };
  let copyfb = null;   // CopyImageSubData's pair

  // A lost context: the browser restores it only if the loss is
  // prevented; restored, every old name is dead (brayer forgets them in
  // br_gpu_lost and makes new ones in br_gpu_restore). These listeners
  // come first, so the page's own (which call those two) see a clean table.
  const canvas = gl.canvas;
  if (canvas && canvas.addEventListener) {
    canvas.addEventListener('webglcontextlost', ev => ev.preventDefault());
    canvas.addEventListener('webglcontextrestored', () => {
      names.length = 1;
      prog = vao = readfb = drawfb = err = 0;
      copyfb = null;
      exts();
    });
  }

  const env = {
    br_gl_GetError: () => { const e = err || gl.getError(); err = 0; return e; },
    br_gl_GetIntegerv: (pname, p) => {
      if (pname === 0x821B) return putint(p, ext.float ? 3 : 0);   // MAJOR_VERSION (0: brayer cannot draw here)
      if (pname === 0x821C) return putint(p, 0);                   // MINOR_VERSION
      const v = gl.getParameter(pname);
      putint(p, typeof v === 'number' ? v : v && v.length ? v[0] : v ? 1 : 0);
    },
    br_gl_Enable: cap => {
      if (cap === 0x864F) { if (ext.clamp) gl.enable(cap); else err = err || 0x0500; return; }   // DEPTH_CLAMP: brayer asks once
      if (cap === 0x8DB9 || cap === 0x884F) return;   // sRGB writes, seamless cubes: always on in WebGL 2
      gl.enable(cap);
    },
    br_gl_Disable: cap => {
      if (cap === 0x864F) { if (ext.clamp) gl.disable(cap); else err = err || 0x0500; return; }
      if (cap === 0x8DB9 || cap === 0x884F) return;
      gl.disable(cap);
    },
    br_gl_Viewport: (x, y, w, h) => gl.viewport(x, y, w, h),
    br_gl_Scissor: (x, y, w, h) => gl.scissor(x, y, w, h),
    br_gl_DepthFunc: f => gl.depthFunc(f),
    br_gl_DepthMask: m => gl.depthMask(!!m),
    br_gl_ColorMask: (r, g, b, a) => gl.colorMask(!!r, !!g, !!b, !!a),
    br_gl_CullFace: m => gl.cullFace(m),
    br_gl_BlendFunc: (s, d) => gl.blendFunc(s, d),
    br_gl_BlendColor: (r, g, b, a) => gl.blendColor(r, g, b, a),
    br_gl_PolygonOffset: (f, u) => gl.polygonOffset(f, u),
    br_gl_ClipControl: (origin, depth) => { if (ext.clip) ext.clip.clipControlEXT(origin, depth); else err = err || 0x0502; },
    br_gl_DrawArrays: (m, first, n) => gl.drawArrays(m, first, n),
    br_gl_DrawArraysInstanced: (m, first, n, k) => gl.drawArraysInstanced(m, first, n, k),
    br_gl_DrawElementsInstanced: (m, n, type, off, k) => gl.drawElementsInstanced(m, n, type, off, k),
    // WEBGL_multi_draw (without it: INVALID_OPERATION, and brayer draws a call a command)
    br_gl_MultiDrawElementsInstanced: (m, counts, type, offs, insts, n) => {
      if (!ext.multi) { err = err || 0x0502; return; }
      heap();
      ext.multi.multiDrawElementsInstancedWEBGL(m, i32, counts >> 2, type, i32, offs >> 2, i32, insts >> 2, n);
    },
    br_gl_MultiDrawArraysInstanced: (m, firsts, counts, insts, n) => {
      if (!ext.multi) { err = err || 0x0502; return; }
      heap();
      ext.multi.multiDrawArraysInstancedWEBGL(m, i32, firsts >> 2, i32, counts >> 2, i32, insts >> 2, n);
    },

    // buffers: edited on the copy-write target, which takes index buffers too
    br_gl_CreateBuffers: (n, p) => gen(n, p, () => gl.createBuffer()),
    br_gl_NamedBufferStorage: (b, size, data, flags) => {
      gl.bindBuffer(COPY_WRITE, obj(b));
      if (data) { heap(); gl.bufferData(COPY_WRITE, u8, gl.DYNAMIC_DRAW, data, size); } else gl.bufferData(COPY_WRITE, size, gl.DYNAMIC_DRAW);
    },
    br_gl_NamedBufferData: (b, size, data, usage) => {
      gl.bindBuffer(COPY_WRITE, obj(b));
      if (data) { heap(); gl.bufferData(COPY_WRITE, u8, usage, data, size); } else gl.bufferData(COPY_WRITE, size, usage);
    },
    br_gl_NamedBufferSubData: (b, off, size, data) => {
      gl.bindBuffer(COPY_WRITE, obj(b));
      heap();
      gl.bufferSubData(COPY_WRITE, off, u8, data, size);
    },
    br_gl_BindBufferBase: (target, i, b) => gl.bindBufferBase(target, i, obj(b)),
    br_gl_BindBuffer: (target, b) => gl.bindBuffer(target, obj(b)),
    br_gl_DeleteBuffers: (n, p) => del(n, p, o => gl.deleteBuffer(o)),
    br_gl_IsBuffer: b => (obj(b) && gl.isBuffer(obj(b)) ? 1 : 0),
    br_gl_GetNamedBufferParameteriv: (b, pname, p) => {
      gl.bindBuffer(COPY_READ, obj(b));
      putint(p, gl.getBufferParameter(COPY_READ, pname) | 0);
    },

    br_gl_CreateVertexArrays: (n, p) => gen(n, p, () => gl.createVertexArray()),
    br_gl_VertexArrayElementBuffer: (a, b) => {
      gl.bindVertexArray(obj(a));
      gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, obj(b));
      gl.bindVertexArray(obj(vao));
    },
    br_gl_BindVertexArray: a => { vao = a; gl.bindVertexArray(obj(a)); },
    br_gl_DeleteVertexArrays: (n, p) => del(n, p, o => gl.deleteVertexArray(o)),

    // textures: edited on a unit of their own
    br_gl_CreateTextures: (target, n, p) => {
      for (let i = 0; i < n; i++) { const k = make(gl.createTexture()); names[k].t = target; putint(p + 4 * i, k); }
    },
    br_gl_TextureStorage2D: (t, levels, fmt, w, h) => gl.texStorage2D(tex(t), levels, fmt, w, h),
    br_gl_TextureStorage3D: (t, levels, fmt, w, h, d) => gl.texStorage3D(tex(t), levels, fmt, w, h, d),
    br_gl_TextureSubImage2D: (t, level, x, y, w, h, fmt, type, p) =>
      gl.texSubImage2D(tex(t), level, x, y, w, h, fmt, type, pixels(p, type)),
    br_gl_TextureSubImage3D: (t, level, x, y, z, w, h, d, fmt, type, p) => {
      const target = tex(t), px = pixels(p, type);
      if (target !== TCUBE) return gl.texSubImage3D(target, level, x, y, z, w, h, d, fmt, type, px);
      for (let k = 0; k < d; k++)   // a cube: its faces as layers
        gl.texSubImage2D(FACE0 + z + k, level, x, y, w, h, fmt, type, px, px && k * w * h * (comps[fmt] || 4));
    },
    br_gl_TextureParameteri: (t, pname, v) => gl.texParameteri(tex(t), pname, v),
    br_gl_TextureParameterf: (t, pname, v) => {
      if (pname === 0x84FE) { if (ext.aniso) gl.texParameterf(tex(t), pname, Math.min(v, maxAniso)); return; }
      gl.texParameterf(tex(t), pname, v);
    },
    br_gl_GenerateTextureMipmap: t => gl.generateMipmap(tex(t)),
    br_gl_BindTextureUnit: (u, t) => {
      gl.activeTexture(gl.TEXTURE0 + u);
      if (t && names[t]) gl.bindTexture(names[t].t, names[t].o);
      else for (const k of [T2D, TARR, T3D, TCUBE]) gl.bindTexture(k, null);
    },
    br_gl_DeleteTextures: (n, p) => del(n, p, o => gl.deleteTexture(o)),
    // a copy between textures: each layer blitted (WebGL 2 has no copyImageSubData)
    br_gl_CopyImageSubData: (s, st, sl, sx, sy, sz, d, dt, dl, dx, dy, dz, w, h, depth) => {
      if (!copyfb) copyfb = [gl.createFramebuffer(), gl.createFramebuffer()];
      gl.bindFramebuffer(READ, copyfb[0]);
      gl.bindFramebuffer(DRAW, copyfb[1]);
      const at = (target, t, level, layer, k) => {
        if (names[t].t === TARR || names[t].t === T3D) gl.framebufferTextureLayer(target, gl.COLOR_ATTACHMENT0, names[t].o, level, layer + k);
        else gl.framebufferTexture2D(target, gl.COLOR_ATTACHMENT0, names[t].t === TCUBE ? FACE0 + layer + k : T2D, names[t].o, level);
      };
      for (let k = 0; k < depth; k++) {
        at(READ, s, sl, sz, k);
        at(DRAW, d, dl, dz, k);
        gl.blitFramebuffer(sx, sy, sx + w, sy + h, dx, dy, dx + w, dy + h, gl.COLOR_BUFFER_BIT, gl.NEAREST);
      }
      gl.bindFramebuffer(READ, obj(readfb));
      backDraw();
    },

    // framebuffers: edited bound to the draw target, then put back
    br_gl_CreateFramebuffers: (n, p) => gen(n, p, () => gl.createFramebuffer()),
    br_gl_NamedFramebufferTexture: (f, att, t, level) => {
      onDraw(f);
      if (!t) gl.framebufferTexture2D(DRAW, att, T2D, null, 0);
      else if (names[t].t === TARR || names[t].t === T3D) gl.framebufferTextureLayer(DRAW, att, names[t].o, level, 0);
      else gl.framebufferTexture2D(DRAW, att, names[t].t === TCUBE ? FACE0 : T2D, names[t].o, level);
      backDraw();
    },
    br_gl_NamedFramebufferTextureLayer: (f, att, t, level, layer) => {
      onDraw(f);
      if (names[t].t === TCUBE) gl.framebufferTexture2D(DRAW, att, FACE0 + layer, names[t].o, level);
      else gl.framebufferTextureLayer(DRAW, att, names[t].o, level, layer);
      backDraw();
    },
    br_gl_NamedFramebufferDrawBuffer: (f, b) => { onDraw(f); gl.drawBuffers([b]); backDraw(); },
    br_gl_BindFramebuffer: (target, f) => {
      if (target !== DRAW) readfb = f;
      if (target !== READ) drawfb = f;
      gl.bindFramebuffer(target, obj(f));
    },
    br_gl_BlitNamedFramebuffer: (r, d, x0, y0, x1, y1, X0, Y0, X1, Y1, mask, filter) => {
      gl.bindFramebuffer(READ, obj(r));
      onDraw(d);
      gl.blitFramebuffer(x0, y0, x1, y1, X0, Y0, X1, Y1, mask, filter);
      gl.bindFramebuffer(READ, obj(readfb));
      backDraw();
    },
    br_gl_ClearNamedFramebufferfv: (f, buffer, i, p) => {
      onDraw(f);
      heap();
      gl.clearBufferfv(buffer, i, f32, p >> 2);
      backDraw();
    },
    br_gl_DeleteFramebuffers: (n, p) => del(n, p, o => gl.deleteFramebuffer(o)),
    br_gl_CreateRenderbuffers: (n, p) => gen(n, p, () => gl.createRenderbuffer()),
    br_gl_NamedRenderbufferStorageMultisample: (r, samples, fmt, w, h) => {
      // (asked once a format: a query waits for everything the GPU
      // process has queued, compiles included)
      if (!(fmt in sampleCounts)) sampleCounts[fmt] = gl.getInternalformatParameter(gl.RENDERBUFFER, fmt, gl.SAMPLES);
      const most = sampleCounts[fmt];
      gl.bindRenderbuffer(gl.RENDERBUFFER, obj(r));
      gl.renderbufferStorageMultisample(gl.RENDERBUFFER, Math.min(samples, most && most.length ? most[0] : 0), fmt, w, h);
    },
    br_gl_NamedFramebufferRenderbuffer: (f, att, target, r) => { onDraw(f); gl.framebufferRenderbuffer(DRAW, att, target, obj(r)); backDraw(); },
    br_gl_DeleteRenderbuffers: (n, p) => del(n, p, o => gl.deleteRenderbuffer(o)),

    // shaders and programs; a program's uniform locations are numbered
    // in the order brayer first asks for them
    br_gl_CreateShader: type => make(gl.createShader(type)),
    br_gl_ShaderSource: (s, n, strs, lens) => {
      heap();
      let src = '';
      for (let i = 0; i < n; i++) src += cstr(u32[(strs >> 2) + i], lens ? i32[(lens >> 2) + i] : -1);
      gl.shaderSource(obj(s), src);
    },
    br_gl_CompileShader: s => gl.compileShader(obj(s)),
    br_gl_GetShaderiv: (s, pname, p) => {
      if (pname === 0x8B84) { const l = gl.getShaderInfoLog(obj(s)) || ''; return putint(p, l.length ? l.length + 1 : 0); }
      putint(p, +gl.getShaderParameter(obj(s), pname));
    },
    br_gl_GetShaderInfoLog: (s, cap, lenp, out) => putlog(gl.getShaderInfoLog(obj(s)), cap, lenp, out),
    br_gl_CreateProgram: () => { const n = make(gl.createProgram()); names[n].locs = new Map(); names[n].lv = []; return n; },
    br_gl_AttachShader: (p, s) => gl.attachShader(obj(p), obj(s)),
    br_gl_LinkProgram: p => gl.linkProgram(obj(p)),
    br_gl_GetProgramiv: (p, pname, out) => {
      if (pname === 0x91B1 && !ext.parallel) return putint(out, 1);   // COMPLETION_STATUS: without the extension, done (asking waits)
      if (pname === 0x8B84) { const l = gl.getProgramInfoLog(obj(p)) || ''; return putint(out, l.length ? l.length + 1 : 0); }
      putint(out, +gl.getProgramParameter(obj(p), pname));
    },
    br_gl_GetProgramInfoLog: (p, cap, lenp, out) => putlog(gl.getProgramInfoLog(obj(p)), cap, lenp, out),
    br_gl_DeleteShader: s => { gl.deleteShader(obj(s)); drop(s); },
    br_gl_DeleteProgram: p => { gl.deleteProgram(obj(p)); drop(p); if (prog === p) prog = 0; },
    br_gl_UseProgram: p => { prog = p; gl.useProgram(obj(p)); },
    br_gl_GetUniformLocation: (p, np) => {
      const r = names[p], name = cstr(np, -1);
      let k = r.locs.get(name);
      if (k === undefined) {
        const l = gl.getUniformLocation(r.o, name);
        k = l ? r.lv.push(l) - 1 : -1;
        r.locs.set(name, k);
      }
      return k;
    },
    br_gl_GetUniformBlockIndex: (p, np) => gl.getUniformBlockIndex(obj(p), cstr(np, -1)),
    br_gl_UniformBlockBinding: (p, i, b) => gl.uniformBlockBinding(obj(p), i, b),
    br_gl_ProgramUniform1i: (p, l, x) => uniform(p, l, (u) => gl.uniform1i(u, x)),
    br_gl_ProgramUniform1f: (p, l, x) => uniform(p, l, (u) => gl.uniform1f(u, x)),
    br_gl_ProgramUniform2f: (p, l, x, y) => uniform(p, l, (u) => gl.uniform2f(u, x, y)),
    br_gl_ProgramUniformMatrix4fv: (p, l, n, tr, m) => uniform(p, l, (u) => { heap(); gl.uniformMatrix4fv(u, !!tr, f32, m >> 2, 16 * n); }),

    br_gl_Flush: () => gl.flush(),
    br_gl_PixelStorei: (pname, v) => gl.pixelStorei(pname, v),
    br_gl_ReadPixels: (x, y, w, h, fmt, type, p) => gl.readPixels(x, y, w, h, fmt, type, pixels(p, type)),
  };
  function putlog(s, cap, lenp, out) {
    heap();
    const b = new TextEncoder().encode(s || '').subarray(0, Math.max(cap - 1, 0));
    u8.set(b, out);
    if (cap > 0) u8[out + b.length] = 0;
    if (lenp) i32[lenp >> 2] = b.length;
  }
  // WebGL 2 has no glProgramUniform: the program is used for the call
  function uniform(p, l, f) {
    if (l < 0 || !names[p]) return;
    if (p !== prog) gl.useProgram(names[p].o);
    f(names[p].lv[l]);
    if (p !== prog) gl.useProgram(obj(prog));
  }
  // debug: every call checked, the first error of each function reported
  // (slow: a getError a call)
  if (debug) {
    const seen = new Set();
    for (const [k, f] of Object.entries(env)) {
      if (k === 'br_gl_GetError') continue;
      env[k] = (...a) => {
        const r = f(...a), e = gl.getError();
        if (e) {
          err = err || e;
          if (!seen.has(k)) {
            seen.add(k);
            let more = '';
            if (/Draw/.test(k) && prog) {   // the program's samplers and their units
              const o = names[prog].o, n = gl.getProgramParameter(o, gl.ACTIVE_UNIFORMS);
              for (let i = 0; i < n; i++) {
                const u = gl.getActiveUniform(o, i), l = gl.getUniformLocation(o, u.name);
                if (l && [0x8B5E, 0x8B60, 0x8B62, 0x8DC1, 0x8DC4, 0x8DD2, 0x8DCA, 0x8DCF, 0x8DD7].includes(u.type))
                  more += ` ${u.name}=${gl.getUniform(o, l)}`;
              }
            }
            debug(`${k}(${a.join(', ')}): GL error 0x${e.toString(16)}${more ? '; samplers:' + more : ''}`);
          }
        }
        return r;
      };
    }
  }
  return env;
}
// the context brayer wants: no multisampling or depth of the canvas's own
// (brayer draws its picture and copies it in), opaque
brayerWebGL.attributes = { antialias: false, depth: false, stencil: false, alpha: false, premultipliedAlpha: false,
                           powerPreference: 'high-performance' };
globalThis.brayerWebGL = brayerWebGL;
})();
