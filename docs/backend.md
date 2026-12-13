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
needs only OpenGL ES 3.0 / WebGL 2 with `EXT_color_buffer_float`; it is
chosen when the implementation is compiled, and the OpenGL 4.5 path is
unchanged. See "WebGL 2" below.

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

Interface as of 2026-12-13 (brayer 1.5, branch `web`). Core3's 3D work
reads this section; changes are dated here.

### Building

The implementation compiles to wasm32 as Core3 compiles its client
module:

    avcc -target wasm32-wasi -ffreestanding -nostdlib -O2 -I<libc> \
         -DBRAYER_WEB -DBRAYER_IMPLEMENTATION -c -x c brayer.h

`web/build.sh` builds `web/demo.c` this way (`web/free/` is a minimal C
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
24 and 16 MiB): the vertex texture is allocated whole when the engine
is made.

### The imports

Module `env`, 76 functions, `br_gl_<Name>` for each OpenGL function brayer
calls (the `BR__GLFUNCS` and `BR__GLFUNCS_ES` lists in the header give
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
objects. `brayerWebGL(gl, memory, log)` with a third argument checks
`getError` after every call and reports the first error of each import
(slow; for finding faults). `web/demo.js` is a complete page.

For Core3: `c3c build --web` accepts only `c3w_` imports today
(`wasm_imports_ok`); it must also accept `br_gl_`. The bridge spreads
`brayerWebGL(gl, () => wasm.memory)` into `c3env`.

### What the GLES3 profile does differently

| OpenGL 4.5                          | GLES3 / WebGL 2                                   |
|-------------------------------------|---------------------------------------------------|
| storage buffers: instances, materials, lights, clusters, light indices, node slots | RGBA32UI data textures, 2048 texels a row, read with `texelFetch` (`br_inst_at` and the like in `common.glsl`) |
| a vertex layout                     | vertices as two texels each, read by `gl_VertexID` (indices absolute: no base vertex) |
| one multi-draw-indirect per pipeline | one `drawElementsInstanced` per command, its first node slot a uniform (`u_root`) |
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
instead of one per pipeline (CAD scenes of thousands of parts), and
texel fetches for what storage buffers held (12 a fragment for the
instance and material). Shadows are still shared between frames as on the
desktop. Not done: `webglcontextlost` (the page reloads), and WebGPU.

### Tested

`web/test.mjs` (in `run.sh`): `web/demo.c`'s nine scenes (hello_cube,
the test scenes, a studio with a picture environment, spot and point
shadows and 4x MSAA, and examples/shaders.c's material code) drawn in
headless Chromium (ANGLE on the GPU) and Firefox, compared with the
native goldens: mean differences 0.005 to 1.0 of 255 (1.0 is the
goldens' own difference from this GPU), and the canvas path within 1 of
the view's picture. Chromium's SwiftShader (no GPU) draws them too.

## Another backend

Every GPU call is in the header's "Backend" section, behind a dozen
internal functions (`br__gl_init`, `br__gl_mesh`, `br__gl_tex`,
`br__gl_draw`, `br__gl_read`, `br__gl_view_free`, `br__gl_bake_now` and
the like). The CPU side (scene, motion, culling, lists of draws, light
clustering, cascades) produces plain arrays of draw commands, instance
slots, lights and clusters, which any API can consume. A Vulkan or Metal
backend would replace that section and translate the shaders (Shokado's
Bento compiler targets SPIR-V, DXIL, AIR and GLSL from one source).
