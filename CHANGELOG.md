# Changelog

Versions follow semantic versioning; the compatibility promise is at the
top of `brayer.h` (by `BRAYER_VERSION`).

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
