# The backend: OpenGL 4.5 and WebGL 2

## Requirements

An OpenGL 4.5 core context (4.6 is used as 4.5), with no extensions
needed. Brayer uses direct state access, `glClipControl` (reversed,
zero-to-one depth), multi-draw-indirect, shader storage buffers, compute
shaders (the environment cubes and the DFG table), image load/store,
timer queries, multisampled textures and texture arrays.

Measured on: Mesa 26 radeonsi (AMD Vega 3) and iris (Intel UHD 620),
headless through EGL surfaceless. AMD, NVIDIA and Intel drivers for
Windows and Linux provide 4.5. macOS (OpenGL 4.1) is not supported.

The GLES3 profile (since 1.5; `BRAYER_GLES3`, implied by `BRAYER_WEB`)
needs only OpenGL ES 3.0 / WebGL 2 with `EXT_color_buffer_float` or
`EXT_color_buffer_half_float` (16-bit float pictures); it is chosen when
the implementation is compiled, and the OpenGL 4.5 path is unchanged.
See "WebGL 2" below.

## Threads and state

Every brayer call is made on the thread where the context is current;
meshes, textures and the environment are uploaded as they are made, views
are drawn by `br_draw`. CPU work inside a frame can run on the host's
workers (`br_host.workers`); GL calls never do.

`br_draw` sets the state it needs for each pass and leaves the context
with: framebuffer 0 bound, no program, no vertex array, depth test, cull
face, blending and sRGB writes off, depth writes on, clip control back to
lower-left and negative-one-to-one. Texture units, buffer bindings and the
viewport are left as the last pass set them. Hooks may change any state;
brayer rebinds what it needs after each hook.

## Resources

| Object                  | Size                                           |
|-------------------------|------------------------------------------------|
| vertex buffer           | `br_desc.vertex_bytes` (32 bytes a vertex)     |
| index buffer            | `br_desc.index_bytes` (4 bytes an index)       |
| instance buffer         | 64 bytes a node                                |
| material buffer         | 128 bytes a material                           |
| texture arrays          | per size class (256 to 2048), grown by doubling|
| environment             | two 128-texel RGBA16F cubes, a 64x64 DFG table |
| per view                | targets and shadow maps, as features need      |

`br_view_stats` reports the GPU memory an engine and a view hold.

## Shaders

The GLSL sources are in `shaders/` and embedded into the header by
`tools/embed.py`, which also checks every variant with glslangValidator.
Programs are built on first use and kept. The host's `shader` callback
sees every source and may replace it.

### Shader changes for other backends to follow

- 2026-12-13 (1.7.0, branch `firstpic`): `mesh.frag`: blending is a
  uniform, `u_blend` (int; was the `BR_BLEND` define, now gone: one
  program serves opaque and blended batches; the backend sets it per
  batch). A new variant, `BR_PREVIEW` (its own `main`: base color and
  texture, the sun unshadowed, the ambient light, `br_tonemap` when direct;
  no material code), with a uniform `u_mask` (int: alpha testing). The
  material's textures are read in a loop (`nt`, up to the last one it
  has) through one `br_mtex`, which loops over the triplanar sides; the
  sun's second cascade near a split is read in the same loop as the
  first. The same results; each written once, because compilers inline
  and unroll, and the lit shader took half a second to compile on Mesa
  (now a quarter). `ao.frag`: the sample loop runs to a uniform,
  `u_samples` (8; was the constant `NS`, which compilers unrolled: half
  the compile time). Program keys (generated, not in `shaders/`): a
  program is per pass, alpha testing and material code, not per sides
  (double-sided materials no longer build their own copies); depth and
  shadow passes leave material code out unless it has vertex code or its
  surface code contains `discard`.
- 2026-12-13 (1.6.0, branch `webplus`): `common.glsl` (GLES3 part):
  `BR_ROOT`, a draw's first node slot: `u_root`, or with `BR_MULTIDRAW`
  (WEBGL_multi_draw) entry `gl_DrawID` of a table of roots that follows
  the frame's slots (`br_slot_at(u_root + gl_DrawID)`; `u_root` is then
  where the batch's entries begin). `mesh.vert` and `line.vert` read
  `br_slot_at(BR_ROOT + gl_InstanceID)` (was `u_root + gl_InstanceID`).
  Generated, not in `shaders/`: GLES3 vertex shaders get `#extension
  GL_ANGLE_multi_draw : require` and `#define BR_MULTIDRAW 1` after the
  version line when the page has multi-draw; without clip control their
  `main` is renamed `br_main_zo` (was `br__main`, which GLSL ES reserves:
  Firefox refused it, so the 6% of browsers without EXT_clip_control drew
  nothing there; fixed). No uniform, binding or pass changed.
- 2026-12-13 (1.4.0, branch `simple`): `common.glsl`: the procedural
  sky's ground fades in as `1.0 - exp(d.y * 5.0)` (was `12.0`; the CPU's
  `br__sky` matches, and the default sky colors in `br_env_set` changed,
  which is data, not shader code). `mesh.frag`: four functions for
  material code, declared before `//@SURFACE`: `br_sun_dir()`,
  `br_sun_light()`, `br_ambient(n)` (defined there) and
  `br_sun_shadow(world, n)` (a prototype, defined after `br_shadow` in the
  lit variant, and as `return 1.0;` in `BR_DEPTH_ONLY` and
  `BR_OUTLINE_PASS`, so surface code compiles in every variant). No
  uniform, binding or pass changed.

## WebGL 2 (the web build, for Core3)

Interface as of 2026-12-13 (brayer 1.6, branch `webplus`; 1.5 on branch
`web`). Core3's 3D work reads this section; changes are dated here.

Changes on 2026-12-13 for 1.6 (all additions; a 1.5 page keeps working
once it serves the new `brayer-webgl.js` with the new wasm):

- Two imports more (78): `MultiDrawElementsInstanced` and
  `MultiDrawArraysInstanced` (WEBGL_multi_draw; they set
  `INVALID_OPERATION` when the browser lacks it, which brayer asks once).
- `brayerWebGL(gl, memory, options)`: options `{ debug, without }`
  (`without`: extensions to act as if absent, for testing fallbacks); a
  function alone is still `debug`. It takes `EXT_color_buffer_half_float`
  where `EXT_color_buffer_float` is missing, answers
  `COMPLETION_STATUS_KHR` (done, without KHR_parallel_shader_compile), and
  listens on `gl.canvas` for `webglcontextlost` (prevents the default, so
  the browser restores) and `webglcontextrestored` (its name table and
  extensions made anew) before the page's own listeners.
- New C calls the page makes: `br_view_warm` (programs begun together,
  polled each frame), `br_gpu_lost` / `br_gpu_restore` (from the page's
  lost and restored listeners), `br_tex_set` and `br_gltfio.made` (glTF
  pictures decoded by the browser, filled in later). `br_desc.restorable`
  is on by default in the web build.
- The test page moved to `web/test.html`; `web/index.html` is the gallery.

### Building

The implementation compiles to wasm32 as Core3 compiles its client
module:

    avcc -target wasm32-wasi -ffreestanding -nostdlib -O2 -I<libc> \
         -DBRAYER_WEB -DBRAYER_IMPLEMENTATION -c -x c brayer.h

`web/build.sh` builds `web/demo.c` and `web/gallery.c` this way (`web/free/` is a minimal C
library for it). The C library brayer's core calls: `memcpy memmove
memset memcmp strlen strcat strstr`, and `sqrtf floorf ceilf fabsf lrintf
sinf cosf tanf asinf acosf atanf atan2f expf logf log2f powf fmod`
(Core3's `rt/free` has the double versions; the float ones are one line
each, as in `web/free/libc.c`). No threads (`br_host.workers` stays
null), no files: textures and glTF bytes come from the page.

### The host

    br_engine *e = br_new(&arena, &desc, &(br_host){.glproc = br_webgl()});

`br_webgl()` is the glproc: it returns the imported functions by name. A
view with `to_framebuffer = 1` draws into the canvas (default
framebuffer), sRGB-encoded. The short way (`br_add`, `br_paint`,
`br_spin`, `br_sun`, `br_look` on the first view) works unchanged;
`br_start`/`br_frame` are the desktop's (a window, a blocking loop) and
are not in the web build: the page runs the loop, from
`requestAnimationFrame`, calling `br_update(e, now)` and `br_draw` only
when `br_wake(e) <= now`. Motion stays in the engine: the server states
it once (`br_move`, `br_spin`), never per-frame positions.

Smaller `br_desc.vertex_bytes` and `index_bytes` suit a page (the demo:
24 and 16 MiB; the gallery 16 and 12): the vertex texture is allocated
whole when the engine is made.

The first picture: call `br_view_warm(e, v)` each frame until it returns
1, and `br_draw` as usual. It begins the programs the view needs and
never waits; while they compile, `br_draw` draws a preview (since 1.7:
simple shading, no effects, its own small program built first) and the
full picture follows. Measured on 2026-12-13 with `web/shots.mjs`
(FIRSTONLY=1 REPS=3, the best of three; vigor, UHD 620, headless
Chromium with ANGLE on Mesa, the gallery at High, 1280x800, a fresh
browser each time with its GPU process started and every shader cache
off; the machine's load average 25 to 30 from other work, so the wall
clock moves by half from run to run), wall ms and the browser's CPU ms:

| scene        | 1.6 first picture | 1.7 preview   | 1.7 full picture |
|--------------|-------------------|---------------|------------------|
| pump station | 5207 (4960 CPU)   | 1311 (1760)   | 5044 (4830)      |
| materials    | 2296 (2450)       | 1754 (2230)   | 3707 (3970)      |
| valve        | 2420 (2700)       | 2246 (2100)   | 4804 (3890)      |
| material code| 4975 (4790)       | 1044 (1820)   | 4809 (4910)      |
| assembly     | 2434 (2520)       | 846 (1650)    | 2237 (3240)      |

The full picture now comes later than 1.6's in three scenes: the preview
and its program come first, and this machine's load stretches the rest.
A repeat visit (the browser's caches on) compiles nothing.

What made it slow, and what changed (each measured as the browser's CPU
time, not the wall clock):

- A browser's GPU process answers every question in order: a `getError`,
  `isBuffer` or `getBufferParameter` waits for every compile begun before
  it. Brayer asked a few each frame (whether the context is its own,
  whether a call left an error) and once in `br_view_warm`; one of them
  waited 4.5 s for the pump station's 20 programs. The web build asks
  none after starting (`brayer-webgl.js`'s debug option checks every call
  instead); `br_view_warm` asks only `COMPLETION_STATUS`.
- The GPU process also compiled them one at a time, so a picture drawn
  with all begun waited for all. The preview's program is begun first,
  the rest a frame after it is built.
- Programs: the lit mesh program cost 0.5 s of CPU on Mesa (each texture
  read written 5 x 3 x 8 times after inlining and unrolling); now 0.25 s
  (see "Shader changes"). Blended batches share the opaque program;
  depth and shadow passes share one program unless material code moves
  vertices or discards; double-sided materials share too: the pump
  station 20 programs to 15, the material code scene 21 to 15.
- A picture environment's bake waited for its program inside
  `br_env_set`; the picture is uploaded there and the bake done at the
  first full draw.
- Program binaries: WebGL has no `getProgramBinary`; browsers keep
  compiled programs themselves (Chromium on disk, by source), so a repeat
  visit with the same brayer compiles nothing (CACHE=1 in
  `web/shots.mjs`). Nothing for brayer to do but keep its sources stable.

A lost context: in the page's `webglcontextlost` listener call
`br_gpu_lost(e)` (stop the loop's GL work; brayer draws nothing until
restored), in `webglcontextrestored` call `br_gpu_restore(e)`; it
returns 1 and the next `br_view_warm`/`br_draw` carry on with the same
picture. This needs `br_desc.restorable` (on by default in the web
build): brayer keeps each mesh's GPU form (32 bytes a vertex, 4 an
index), each texture at its size class (4 bytes a texel) and an image
environment's floats. Off (`-1`), `br_gpu_restore` returns 0 and says
so: the page makes its scene again. In tests, call `restoreContext` after
the lost event's dispatch has finished (Chromium refuses it during).

glTF from the page: fetch the bytes (`fetch` then `arrayBuffer`), copy
them into the module's memory, call `br_gltf_load` with a `decode` that
hands the picture's bytes to the page (an import) and returns a small
placeholder, and `made`, which tells which texture that picture became.
The page decodes with `createImageBitmap(blob, {premultiplyAlpha: 'none',
colorSpaceConversion: 'none'})`, reads the RGBA through an
OffscreenCanvas, and calls `br_tex_set`: the model shows at once, its
pictures as they decode (`web/gallery.c` `g_gltf`, `web/gallery.js`
`decode`).

### The imports

Module `env`, 78 functions, `br_gl_<Name>` for each OpenGL function brayer
calls (the `BR__GLFUNCS`, `BR__GLFUNCS_ES` and `BR__GLFUNCS_ESOPT` lists in the header give
their C signatures; on wasm32 pointers, `int`, `unsigned` and `ptrdiff_t`
are i32, `float` is f32):

    GetError GetIntegerv Enable Disable Viewport Scissor DepthFunc DepthMask
    ColorMask CullFace BlendFunc BlendColor PolygonOffset ClipControl
    DrawArrays DrawArraysInstanced DrawElementsInstanced
    CreateBuffers NamedBufferStorage NamedBufferData NamedBufferSubData
    BindBufferBase BindBuffer DeleteBuffers IsBuffer GetNamedBufferParameteriv
    CreateVertexArrays VertexArrayElementBuffer BindVertexArray DeleteVertexArrays
    CreateTextures TextureStorage2D TextureStorage3D TextureSubImage2D
    TextureSubImage3D TextureParameteri TextureParameterf GenerateTextureMipmap
    BindTextureUnit DeleteTextures CopyImageSubData
    CreateFramebuffers NamedFramebufferTexture NamedFramebufferTextureLayer
    NamedFramebufferDrawBuffer BindFramebuffer BlitNamedFramebuffer
    ClearNamedFramebufferfv DeleteFramebuffers CreateRenderbuffers
    NamedRenderbufferStorageMultisample NamedFramebufferRenderbuffer
    DeleteRenderbuffers CreateShader ShaderSource CompileShader GetShaderiv
    GetShaderInfoLog CreateProgram AttachShader LinkProgram GetProgramiv
    GetProgramInfoLog DeleteShader DeleteProgram UseProgram GetUniformLocation
    GetUniformBlockIndex UniformBlockBinding ProgramUniform1i ProgramUniform1f
    ProgramUniform2f ProgramUniformMatrix4fv Flush PixelStorei ReadPixels
    MultiDrawElementsInstanced MultiDrawArraysInstanced

They are OpenGL 4.5's direct-state-access calls, which the GLES3 profile
also runs on a desktop 4.5 context (how `run.sh` tests it without a
browser). `web/brayer-webgl.js` (one classic script, no DOM use, so it
also runs in a Worker over an OffscreenCanvas) gives all of them:

    const gl = canvas.getContext('webgl2', brayerWebGL.attributes);
    let memory;
    const env = { ...brayerWebGL(gl, () => memory), /* the program's */ };
    const { instance } = await WebAssembly.instantiateStreaming(fetch(url), { env });
    memory = instance.exports.memory;

Each import does the edit with WebGL's bind-to-edit calls and puts back
what brayer had bound (edits use a texture unit of their own and the
copy-write buffer target). GL names are indexes into one table of WebGL
objects. `brayerWebGL(gl, memory, {debug})` checks `getError` after
every call and reports the first error of each import (slow; for finding
faults). `web/demo.js` is a complete page; `web/gallery.js` a complete
application (sizing, input, quality, labels, glTF, a lost context).

For Core3: `c3c build --web` accepts only `c3w_` imports today
(`wasm_imports_ok`); it must also accept `br_gl_`. The bridge spreads
`brayerWebGL(gl, () => wasm.memory)` into `c3env`.

### What the GLES3 profile does differently

| OpenGL 4.5                          | GLES3 / WebGL 2                                   |
|-------------------------------------|---------------------------------------------------|
| storage buffers: instances, materials, lights, clusters, light indices, node slots | RGBA32UI data textures, 2048 texels a row, read with `texelFetch` (`br_inst_at` and the like in `common.glsl`) |
| a vertex layout                     | vertices as two texels each, read by `gl_VertexID` (indices absolute: no base vertex) |
| one multi-draw-indirect per pipeline | WEBGL_multi_draw: one call a pipeline, each draw's first node slot found by `gl_DrawID`; without it one `drawElementsInstanced` a command, its first node slot a uniform (`u_root`) |
| compute shaders (environment cubes, DFG table) | the same code drawn as fragment passes, a face and level at a time |
| `layout(binding = N)`               | taken out of the source and set after linking (`br__es_lower`) |
| multisampled textures, tone mapped per sample | multisampled renderbuffers, resolved by a blit before tone mapping |
| linear filtering of depth (AO)      | four `texelFetch`es mixed in `ao.frag` |
| `glClipControl`                     | `EXT_clip_control`; without it depth is mapped in the vertex shaders (`2z - w`) |
| depth clamp for shadow casters      | `EXT_depth_clamp`; without it casters before a cascade's near plane are flattened onto it in the vertex shader |
| asynchronous readback               | `br_view_read_begin`/`end` read at `end`, waiting |
| timer queries                       | none: `br_view_stats` GPU times are 0 |
| `TEXTURE_CUBE_MAP_SEAMLESS`, `FRAMEBUFFER_SRGB` toggles | always on in ES 3 (sRGB targets always encode) |

Every view feature works: shadows (sun cascades, spot and point lights),
sky and picture environments, fog, HDR and tone mapping, AO, bloom,
outlines, refinement, grid, lines, MSAA, prepass, material code
(`br_shader_make`, `br_time`). What costs more: a draw call per command
without WEBGL_multi_draw, and texel fetches for what storage buffers held
(12 a fragment for the instance and material). Shadows are still shared
between frames as on the desktop. Not done: WebGPU (see below).

### Reach: what WebGL 2 devices have, and what brayer does without it

Shares of WebGL 2 browsers from web3dsurvey.com (read 2026-12-13; the
site gives no date of its own). What brayer needs and what it does where
a capability is missing:

| capability | share | without it |
|------------|-------|------------|
| EXT_color_buffer_float | 99.97% | EXT_color_buffer_half_float (92.6% overall; Chromium has it): every target brayer renders to is a 16-bit float one, so the picture is the same (tested) |
| neither of those | about 0.03% | stated, never silent: `br_new` says "OpenGL ES 3.0 or WebGL 2 (with color buffer float) is needed; drawing is off" (BR_D_GL), the page shows it |
| EXT_clip_control | 94.2% | depth mapped in the vertex shaders (tested; was broken in Firefox in 1.5, fixed) |
| EXT_depth_clamp | 91% | casters before a cascade's near plane flattened onto it (tested) |
| WEBGL_multi_draw | 93.5% | a draw call a command (the same picture to the bit, tested) |
| KHR_parallel_shader_compile | 76.4% | programs still begun together; the first draw waits |
| EXT_texture_filter_anisotropic | 99.5% | trilinear filtering (textures blur at grazing angles) |
| OES_texture_float_linear | 91.1% | not needed: brayer filters only 16-bit floats and compares depth |
| EXT_float_blend | 93.9% | not needed: brayer blends only into 16-bit floats |
| MAX_TEXTURE_SIZE | 4096 on 100%, 8192 on 98% | data textures are 2048 wide; the vertex texture is `vertex_bytes / 32768` rows (16 MiB: 512); the gallery caps the canvas at 4096 a side |
| MAX_TEXTURE_IMAGE_UNITS, vertex units | 16 on 100% (24 on 14%) | the mesh fragment shader samples 15 textures, the vertex shader 3; units 0 to 19 of the 32 combined every device has |
| MAX_UNIFORM_BLOCK_SIZE | 16 KiB on 100% | brayer's frame block is under 1 KiB |
| MAX_SAMPLES | 4 on 100%, 8 on 64% | `msaa` is clamped to what the device has |
| high-precision floats in fragment shaders | required by GLSL ES 3.00 | not a WebGL 2 variable |

Quality is chosen by the page, visibly: `web/gallery.js` has three
tiers (Low: sun shadows with one cascade, 2x MSAA, one device pixel a
CSS pixel; Medium: two cascades, AO, bloom, 2x MSAA, up to 1.5 device
pixels; High: three cascades, AO, bloom, 4x MSAA, refinement, up to 2),
starts at Medium on touch screens and High elsewhere, steps down once
when the median frame of 90 is over 22 ms, and always shows which tier
it is on and why.

### Tested

`web/test.mjs` (in `run.sh`): `web/demo.c`'s nine scenes (hello_cube,
the test scenes, a studio with a picture environment, spot and point
shadows and 4x MSAA, and examples/shaders.c's material code) drawn in
headless Chromium (ANGLE on the GPU) and Firefox, compared with the
native goldens: mean differences 0.005 to 1.0 of 255 (1.0 is the
goldens' own difference from this GPU), and the canvas path within 1 of
the view's picture. Chromium's SwiftShader (no GPU) draws them too.
Since 1.6 also: multi-draw off against on (identical), the optional
extensions all absent ("bare"), half-float targets, a lost and restored
context (identical), and the gallery's five scenes (each starts, draws,
moves and gets its pictures with no diagnostic). `BENCH=1` measures 2,000
separate parts with multi-draw and without; `web/shots.mjs` takes the
gallery's screenshots and times on a desktop and a phone profile.

### Textures for the web: KTX2 and Basis Universal (not adopted)

Looked at on 2026-12-13. No compressed texture format reaches every
WebGL 2 device (web3dsurvey: S3TC/BC 86.6%, but 31% of Android; ETC2
47.7% and ASTC 48.0%, about 99.8% on phones but 3% on Windows; BPTC
85.5%). One file for every device therefore means Basis Universal
(ETC1S or UASTC in KTX2) transcoded in the page to whichever format the
device has. What that costs and gives:

- The transcoder: three.js ships it as 527 kB of wasm and 57.5 kB of
  script (three 0.187), more than all of brayer's web build (the gallery:
  428 kB). Or a C transcoder compiled in: tens of thousands of lines,
  three times brayer's size, to own and test.
- On disk: ETC1S is about 0.3 to 3 bits a texel, UASTC 8 (about 2.25
  after supercompression); a PNG or JPEG of a painted surface is often as
  small (the Khronos guide's duck: 118 KB PNG, 116 KB KTX2).
- In GPU memory: 4 to 8 bits a texel against brayer's 32 (the duck: 1.5
  MB to 277 KB). This is the real gain, for scenes with hundreds of
  megabytes of pictures.
- Brayer's texture classes are 2D arrays of RGBA8 at four sizes; a
  compressed class needs its own format per device, its own arrays and a
  path in every material fetch's choice.

For what brayer draws (machines, plants, CAD: few pictures, mostly
material colours) the GPU memory is not the limit, and the page decodes
PNG and JPEG with the browser's own decoder (`createImageBitmap`, off the
main thread) at no size cost. So: not adopted. Revisit when a scene's
pictures pass a few hundred megabytes; the step then is a `br_tex_make`
taking BC7 or ASTC blocks the page has transcoded, not a transcoder
inside brayer.

### WebGPU (not done: what it would take, on anvil's `gpu`)

anvil's `gpu` branch (phase 1) compiles C kernels and draw stages to
SPIR-V, WGSL and GLSL ES 3.00 and runs them on Vulkan, WebGPU, WebGL 2
and the CPU. Brayer on it would get back what the GLES3 profile gives up:
storage buffers instead of data textures (12 fewer texel fetches a
fragment), compute for the environment and DFG bakes, indirect draws (one
call a pipeline from GPU-written commands, and GPU culling), timestamp
queries for the GPU times, and one shader source for every backend.
What `gpu` would need first, as its own phase 2 list says: textures and
samplers (brayer's 2D arrays, cubes, depth compare for shadows),
`discard` (alpha cut-outs), more than one target a draw (the prepass
writes colour and normals), indexed draws, and render targets in float
formats with MSAA. Then brayer's shaders become `__vertex__` and
`__pixel__` C functions, and its backend section is rewritten on
`gpu_draw` and `gpu_launch`; the CPU side (motion, culling, lists of
draws, clusters) stays as it is.

## Another backend

Every GPU call is in the header's "Backend" section, behind a dozen
internal functions (`br__gl_init`, `br__gl_mesh`, `br__gl_tex`,
`br__gl_draw`, `br__gl_read`, `br__gl_view_free`, `br__gl_bake_now` and
the like). The CPU side (scene, motion, culling, lists of draws, light
clustering, cascades) produces plain arrays of draw commands, instance
slots, lights and clusters, which any API can consume. A Vulkan or Metal
backend would replace that section and translate the shaders (Shokado's
Bento compiler targets SPIR-V, DXIL, AIR and GLSL from one source).
