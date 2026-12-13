# The backend: OpenGL 4.5

## Requirements

An OpenGL 4.5 core context (4.6 is used as 4.5), with no extensions
needed. Brayer uses direct state access, `glClipControl` (reversed,
zero-to-one depth), multi-draw-indirect, shader storage buffers, compute
shaders (the environment cubes and the DFG table), image load/store,
timer queries, multisampled textures and texture arrays.

Measured on: Mesa 26 radeonsi (AMD Vega 3) and iris (Intel UHD 620),
headless through EGL surfaceless. AMD, NVIDIA and Intel drivers for
Windows and Linux provide 4.5. macOS (OpenGL 4.1) and OpenGL ES are not
supported.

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

## Another backend

Every GPU call is in the header's "Backend" section, behind a dozen
internal functions (`br__gl_init`, `br__gl_mesh`, `br__gl_tex`,
`br__gl_draw`, `br__gl_read`, `br__gl_view_free`, `br__gl_bake_now` and
the like). The CPU side (scene, motion, culling, lists of draws, light
clustering, cascades) produces plain arrays of draw commands, instance
slots, lights and clusters, which any API can consume. A Vulkan or Metal
backend would replace that section and translate the shaders (Shokado's
Bento compiler targets SPIR-V, DXIL, AIR and GLSL from one source).
