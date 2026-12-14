# Changelog

Versions follow semantic versioning; the compatibility promise is at the
top of `brayer.h` (by `BRAYER_VERSION`).

## 1.7.0 (2026-12-13)

Added (compatible with 1.6):

- A preview while shaders compile: between `br_view_warm` saying 0 and
  saying 1, `br_draw` draws simple shading (base color and texture, the
  sun unshadowed, the ambient light; no material code or effects) from a
  small program built first, and the full picture follows. The gallery
  shows its first picture in 0.8 to 2.2 s cold on a loaded UHD 620
  (1.6: 2.3 to 5.2 s).

Changed (the same pictures):

- Fewer, cheaper programs: blending is a uniform, not a variant; depth and
  shadow passes leave out material code that neither moves vertices nor
  discards; double-sided materials share programs (the pump station 20
  programs to 15). The lit shader's texture reads and the AO loop are
  written so compilers do not multiply them (Mesa: 0.5 s to 0.25 s).
- WebGL: no `getError`, `isBuffer` or `getBufferParameter` after start
  (each waited in the browser's GPU process for every compile begun; one
  held the pump station's first picture 4.5 s); renderbuffer sample counts
  asked once a format. A picture environment's bake no longer waits for
  its program inside `br_env_set`.
- `web/free/libc.c`: memset and memcpy 8 bytes at a time.
- `web/shots.mjs` measures first pictures cold (a fresh browser a scene,
  caches off) by wall clock and by the browser's CPU time.

## 1.6.0 (2026-12-13)

Added (compatible with 1.5; the OpenGL 4.5 path draws the same):

- `br_view_warm`: every program a view needs begun at once, never
  waiting (KHR_parallel_shader_compile); the page shows "compiling"
  instead of a frozen first frame. Programs are checked once linked, not
  shader by shader, and blended batches no longer build shadow programs.
- `br_gpu_lost`, `br_gpu_restore` and `br_desc.restorable` (on by default
  in the web build): a lost WebGL context comes back with the same
  picture, from copies brayer keeps of meshes, textures and an image
  environment.
- `br_tex_set` (a texture's pixels replaced, its handle kept) and
  `br_gltfio.made`: glTF pictures decoded by the browser arrive after the
  model is shown.
- WebGL 2: WEBGL_multi_draw (one call a pipeline, `gl_DrawID`; two
  imports more, 78), EXT_color_buffer_half_float where float targets are
  missing, `webglcontextlost`/`restored` handled in `brayer-webgl.js`,
  which also takes `{ debug, without }`.
- `web/index.html`: a gallery (a pumping plant with alarms and picking,
  materials in a studio light, a glTF valve, material code, a 3,000-part
  assembly) with quality tiers it shows, touch orbit and pinch, sizing by
  device pixels; `web/gallery.c`, `web/gallery.js`, `web/assets/valve.glb`
  (made by `tools/make_glb.py`); `web/shots.mjs` (screenshots and times on
  a desktop and a phone profile). The test page is now `web/test.html`.

Fixed:

- Without EXT_clip_control (6% of browsers) the vertex shaders' renamed
  `main` was `br__main`, an identifier GLSL ES reserves: Firefox refused
  every shader and drew nothing.

## 1.5.0 (2026-12-13)

Added (compatible with 1.4; the OpenGL 4.5 path unchanged):

- WebGL 2: the GLES3 profile (`BRAYER_GLES3`; `BRAYER_WEB` for wasm32
  adds `br_webgl()`, the glproc over 76 imports `br_gl_<Name>`), GLSL ES
  3.00 variants of every shader, and `web/brayer-webgl.js`, the one script
  a page needs. Every view feature draws in Chromium and Firefox and
  matches the native goldens (`web/test.mjs`, in `run.sh`); what differs
  and why is in `docs/backend.md`.
- `web/demo.c` and `web/index.html`: hello_cube, the test scenes, a
  studio and examples/shaders.c in a browser; natively, the same program
  measures frame times.

Fixed:

- Ambient occlusion wrote 1e6 as the far depth into a half-float target:
  infinity on some GPUs (SwiftShader), NaN through the blur and bloom, a
  black picture. Now 6e4.

## 1.4.0 (2026-12-13)

Added (compatible with 1.3; nothing removed or changed in meaning):

- The short way, one call each, every one a few lines of the full
  interface and returning its handles: `br_paint` (a material from a
  0xRRGGBB color, roughness, metallic), `br_add` (a node drawing a mesh
  with a material), `br_spin`, `br_bob`, `br_glide` (motion that reads as
  intent), `br_sun` (a warm white sun of intensity 3 with shadows),
  `br_main_view` and `br_look`.
- In the hosted layer, a whole program: `br_start` (GL context, engine
  and a `BR_RICH` view; a window through SDL3 when `BRAYER_SDL` is
  defined, headless without a title), `br_frame` (one frame in the
  window: waits for input or `br_wake`, mouse orbit and zoom, 0 once
  closed), `br_snap` (the picture at a time, refined, to a PNG),
  `br_end`. The example scene of a box, a sphere and a torus with a sun
  and a sky went from 118 lines to 27.
- `BR_RICH`: shadows, ambient occlusion, sky, bloom and refinement.
- Functions for material code: `br_sun_dir`, `br_sun_light`,
  `br_sun_shadow`, `br_ambient`, so surface code can light itself (toon
  shading). `examples/shaders.c`: toon shading, a pulsing alarm glow, flow
  along a pipe; the same three in `docs/customizing.md`.
- Material code that calls `br_time()` keeps its views drawing: while a
  material uses it, each `br_update` at a new time is a change and
  `br_wake` says now. Before, such code froze unless something else moved.
- The header defines `_POSIX_C_SOURCE` for the hosted implementation when
  it is included before any system header.

Changed:

- The default sky lights less and less blue: on a horizontal surface it
  gives 27 percent of what the sun of `br_sun` gives (was 44), blue over
  red 2.3 (was 2.6), so shadows are deeper and less blue; its ground is a
  neutral grey that fades into the horizon's haze over about 12 degrees
  (was 5, from a brown ground). Pictures under the default sky change;
  the image tests' goldens `spheres`, `features`, `refined` and `cad` were
  made again. Scenes with their own `br_env_set` colors or a picture
  environment draw as before, but for the slower fade below the horizon.

Fixed:

- `br_torus` was wound inside out (its triangles clockwise seen from
  outside), so back-face culling showed the inside of its far wall: dark
  pinched spots on the inner ring and a streak along the outer edge, and
  self-shadowing from the wrong side. A cone's apex now has the normal
  halfway across each of its triangles instead of its first edge's.
  `tests/core.c` checks every shape: unit normals that agree with the
  surface, outward winding, one normal where seams meet.

## 1.3.1

Fixed:

- GL errors after `br_draw` when another renderer drew in brayer's
  context, as SDL3's accelerated window surface does after
  `br_hostgl_current` (SDL still believes its own context current). Brayer
  now clears errors it finds left in its context and reports them once
  (`BR_D_GL`, saying what the host must do: give the toolkit its context
  back after brayer's calls; with SDL, `SDL_GL_MakeCurrent(window, NULL)`),
  and resets the pixel-store state and pixel buffer bindings its uploads
  and reads depend on, which such a renderer leaves changed.

## 1.3.0

Added (compatible with 1.2):

- `br_hostgl_current`: makes the hosted layer's context current again,
  for hosts that keep a GL context of their own on the same thread.
- Brayer notices when the current GL context is not its own (one that
  does not share its objects): `br_draw`, the reads, uploads, the
  environment bake and `br_free` report it once (`BR_D_GL`, naming the
  call) and do no GL work, instead of drawing into, or failing with GL
  errors in, the other context. A frame where nothing changed is not
  checked: idle frames cost what they did.

## 1.2.0

Added (compatible with 1.1):

- `br_view_read_begin` and `br_view_read_end`: reading the picture back
  without waiting for the GPU. The copy goes into a buffer behind a fence;
  `br_view_read_end` returns the newest finished picture, or 0 at once.
  Pictures arrive about a frame late, in order, each once, and the last
  one always arrives; a copy begun at another size is dropped. While two
  copies are in flight and unfinished, `br_draw` on that view holds its
  change (returns 0; `br_wake` still says now), so drawing stays at most
  two pictures ahead of the GPU instead of queueing frames nobody sees.
  For hosts that show the picture through the CPU (software compositing,
  a remote view), which with `br_view_read` waited for the GPU every
  frame: on an Intel UHD 620, a turning cube at 1920x1080 goes from 67 to
  110 pictures a second (800x600: 189 to 375).
- `bench readback [w h]`: that measurement.

## 1.1.0

Added (compatible with 1.0):

- Color grading in `br_viewdesc`: `grade_gain` (white balance),
  `grade_saturation`, `grade_contrast`, `vignette`. Applied after tone
  mapping to lit pixels only; display colors stay exact. Zero leaves the
  picture unchanged; any non-zero value implies `BR_HDR`.
- `br_view_camera_path`: the camera follows Catmull-Rom curves through
  keys, optionally looping; the engine animates it and `br_wake` knows.
- `br_mat_get` and `br_light_get`: a material's or light's description,
  to change and set again.
- `br_node_child` and `br_node_next`: walking the node tree.
- `examples/`: demo programs and a launcher (see the README).

Faster (same pictures):

- Triplanar textures skip the projections that add under 2% to a pixel,
  so a floor or a wall samples once instead of three times.
- Views with no grading skip the grading arithmetic in the final pass.

Fixed:

- The background of a picture environment (`BR_SKY` with `BR_ENV_IMAGE`)
  was drawn from the 128-texel cube that lights surfaces: about 81 texels
  a radian against roughly 1000 to 2300 pixels a radian on a 1080p screen,
  so it was blurred into blocks. It is now drawn from the picture itself,
  at its own resolution (bicubic when magnified, through mips when
  minified, seamless at the wrap and the poles). The picture is kept with
  mips: 8 bytes a texel plus a third (a 4096x2048 picture: 85 MiB; 2k:
  21 MiB). The bake reads it at the cube's density, so a large picture's
  lighting is averaged instead of point sampled.
- The sky broke into facets and streaks as the camera went far from the
  origin (zooming out): its direction was the difference of two points
  unprojected just in front of the eye, which loses its precision at large
  coordinates. It now comes from the projection and the camera's rotation
  only, so the sky depends on the view's direction alone. Picking rays had
  the same flaw and the same fix.
- Refinement: the first frame blended with whatever a new accumulation
  texture held, so a NaN left there by the driver (seen at some sizes)
  could take out a whole color channel for good. It now replaces it.

## 1.0.0

The first release.

Rendering:

- OpenGL 4.5 core backend through the host's loader; headless EGL in the
  hosted layer.
- Clustered forward shading with MSAA; Filament's material model with
  multiple-scattering compensation; image lighting from spherical
  harmonics and a prefiltered cube; procedural sky, uniform color or HDR
  picture environments.
- Shadows: the sun's stable cascades with dirty-rectangle updates; spot
  and point lights in a cached 16-tile atlas.
- Feature bits per view: shadows, ambient occlusion, bloom, fog,
  outlines, grid, sky, HDR, depth prepass, refinement of still pictures.
- Exact display colors (unlit materials, lines, grid, background) in every
  path; PBR Neutral, ACES and linear tone mapping.
- Multi-draw-indirect submission; culling over packed, Morton-ordered
  blocks; small-feature culling; idle frames that cost no GPU work.

Scene and motion:

- Node tree with meshes, materials, tint, flags, layers; shapes; line
  meshes; textures in size-class arrays.
- Motion as data (hold, tween, rate with soft limits, wave, keyframed
  path) on position, rotation, scale and tint, with continuous blends;
  `br_wake` for hosts that sleep.
- Picking and ray casts on the CPU with per-mesh BVHs; projection to
  pixels.
- glTF 2.0 loading and unloading; PNG reading and writing.

Extension:

- Material shaders (surface and vertex GLSL), pass hooks, a shader source
  hook, host workers, host-provided memory.

Release engineering:

- One test runner (`run.sh`): gcc, clang and avcc builds, pedantic C99
  with warnings as errors, ASan and UBSan, image tests against goldens
  and a CPU reference integrator, fuzz corpus replay.
- Fuzzed parsers (glTF, JSON, PNG, inflate) with allocation failure
  injection; the corpus is checked in.
- Benchmarks with a recorded Vega 3 baseline and a comparison script.

Before 1.0 (development history in git): `br_material` became
`br_mat_make`, `br_matdefaults` `br_mat_defaults`, `br_env` `br_env_set`,
`br_view_camera` `br_view_set_camera`, `br_view_getcamera`
`br_view_get_camera`, `br_node_flags` `br_node_set_flags`, `br_node_tint`
`br_node_set_tint`, `br_set_clock` `br_clock_set`; `br_node_position` was
removed (use `br_shown`); `br_desc.keep_geometry` became
`no_pick_geometry`; `br_host.glproc` returns a function pointer
(`br_glproc`); the AgX tone mapper was removed.
