# Status

Version 0.1.0. Everything below is measured; the commands to repeat each
number are given.

## Milestones

1. **Core and renderer** (done): arenas, math, pools and handles, the node
   tree, motion, OpenGL 4.5 backend, clustered forward PBR, cascaded
   shadows (sun cascades, spot and point light atlas), environment
   lighting, AO, bloom,
   fog, outlines, grid, sky,
   refinement, lines, picking, hooks, custom material shaders, hosted layer
   (headless EGL, PNG, threads).
2. **glTF 2.0 and PNG** (done): JSON, GLB, accessors, materials,
   textures, the node tree, animations; inflate and PNG decoding; fuzzed.
3. **Tests** (done): `tests/core.c` (42 checks), `tests/render.c` (31
   checks: goldens, CPU reference, white furnace, exact display colors,
   idle, refinement, determinism, partial shadow updates vs full redraw,
   picking vs picture, custom shaders and hooks, spot and point light
   shadows, PNG round trip), one runner (`run.sh`).
4. **Performance on the Vega 3** (done, first round): dirty-rectangle
   shadows, Morton-ordered culling blocks with packed per-drawable
   records, small-feature culling, per-sample tone-mapped resolve,
   quarter-size bloom, depth-equal prepass, single-pass light clustering,
   counting-group ordering of shadow lists, parallel cascade lists.
   CAD CPU per frame went from 33 ms to 11 ms (100k nodes), the lean HMI
   shadow pass from 4.1 ms to 0.7 ms, bloom from 5.3 ms to 2.4 ms (1080p).

## Measurements

Reference machine: panel-shop-1, AMD Ryzen 3 3200U, Radeon Vega 3
(radeonsi, Mesa 26.2.5), 5.7 GiB, headless EGL. `bench/bench.c`, 200
frames of motion after 30 warm-up frames, GPU time from timer queries
(never waited for), wall time with `glFinish` each frame. Workers: 3
threads (`BR_THREADS=3`).

### Frames while things move

| Scene, 1280x720          | GPU ms | wall ms | CPU draw ms | triangles |
|--------------------------|-------:|--------:|------------:|----------:|
| line (lean HMI view)     |   5.10 |    5.96 |        0.34 |     10k   |
| line-rich (AO, bloom...) |   8.31 |    9.42 |        0.52 |     10k   |
| cad (100k parts)         |  53.8  |   66.1  |       11.4  |    6.5M   |
| game (256 lights)        |  19.9  |   22.9  |        2.0  |    0.37M  |

| Scene, 1920x1080         | GPU ms | wall ms | CPU draw ms |
|--------------------------|-------:|--------:|------------:|
| line (lean HMI view)     |   8.75 |    9.73 |        0.42 |
| line-rich                |  16.7  |   18.0  |        0.67 |
| cad (100k parts)         |  68.6  |   81.1  |       11.6  |
| game (256 lights)        |  38.4  |   41.8  |        2.2  |

- line: the plating line (40 tanks, rails, two hoists and a shuttle on
  `br_move` motions, labels, walkway lines), `BR_SHADOWS | BR_GRID`, 4x
  MSAA. The shadow pass costs 0.3 to 0.7 ms while hoists move: only the
  rectangles of the shadow maps the moving parts cover are redrawn.
- line-rich adds AO, sky, outlines, bloom and refinement.
- cad: 100,000 parts of an assembly (plates, bolts, nuts, pipes, flanges),
  orbiting camera (so every cascade is redrawn every frame), shadows, AO,
  outline, refinement, small-feature culling at 2 px (17k of 100k parts
  drawn). Triangle-bound.
- game: 2,000 textured, normal-mapped objects of 200 materials, 256
  wandering point lights, a sun, fog, bloom, AO, depth prepass.

### Idle

Every scene, after motion stops and refinement finishes: **0.16 to 0.40
microseconds** of CPU per `br_update` + `br_draw`, **no GPU work**, 0 frames
drawn in 100,000 calls, `br_wake` returns +infinity.

The HMI duty cycle (`bench hmi-loop`, 1920x1080, 20 s: one hoist move at 2
s lasting about 4.5 s, the host sleeping until `br_wake` or 1 Hz
housekeeping): **410 frames drawn, 422 wakeups, 463 ms of process CPU in
20 s (2.3% of one core) including shader compilation**; panel-shop-2 gives
the same (405 frames, 477 ms); the 13.5 s of
stillness cost 12 wakeups and no drawing.

### Memory

Process RSS 168 to 181 MiB, of which the Mesa driver is most (radeonsi
and its compiler); the engine's own arena for 120k nodes is about 50 MiB.
GPU memory 217 to 335 MiB, mostly the fixed geometry buffers asked for in
`br_desc` (64 MiB of vertices and 64 MiB of indices in the benchmark) and
the view's targets.

### Image quality

- **Against a brute-force reference**: `tests/render.c` integrates the
  same model (Filament's BRDF with multiple-scattering compensation) under
  the procedural sky by Monte Carlo on the CPU, 20,000 samples a point, on
  true spheres, and compares with the GPU's real-time shading (DFG table,
  SH9 diffuse, prefiltered specular cube). Mean difference **0.60 of 255**
  in 8-bit sRGB, worst point 4.4 of 255, across roughness 0 to 1 for
  dielectrics and metals. Errors grow with roughness on metals (1.2 of 255
  at roughness 0.83), the prefiltered cube's coarse levels.
- **White furnace**: white metals in a white world come out at 255 at
  every roughness (energy compensation exact).
- **Across GPUs**: goldens made on Intel UHD 620 (iris) match the Vega 3
  (radeonsi) with mean differences of 0.10 to 0.38 of 255 and under 0.07%
  of pixels off by more than 24, on both panel-shop machines.
- **Display colors**: unlit materials, lines and the background come out
  within 1 of 255 of the sRGB value given, in both the direct and the HDR
  paths (tone mapping weight carried in alpha).
- **Not done**: a comparison against Blender Cycles. Downloading and
  running a Blender release on core-customs was refused by the
  permission system; it needs the user's go-ahead (see "Decisions").

### Correctness

- ASan and UBSan over the CPU tests and the fuzz corpus: clean.
- Fuzzing (libFuzzer, ASan, UBSan, allocation failure injection by fixed
  small arenas, one target for glTF/GLB/JSON/accessors/animations and PNG
  with inflate) on core-customs, 4 workers at nice 19: a first run of 33
  minutes (5.1 million inputs, 2,841 edges) on an earlier build, and a run
  on the final code (590,000 inputs, 2,917 edges; slower because another
  agent's fuzzer shared the machine): **no crashes, leaks or undefined
  behaviour**. The merged corpus (658 inputs) is in `fuzz/corpus` and is
  replayed clean under ASan and UBSan by `run.sh`. Both runs were stopped
  before their planned 2 hours and 45 minutes, to clean up the shared
  machine within this session.
- `-std=c99 -pedantic -Werror` for the header's interface; gcc and clang
  `-Wall -Wextra` for the implementation.
- Determinism: same input, same pixels (two views); same motions and
  culling with 0 or 4 worker threads (hash of world matrices over 30
  frames).

### Build speed

`avcc` (anvil's C compiler) builds `tests/core.c` with the whole header in
0.14 s against gcc's 16 s with sanitizers; it compiled everything here
correctly (no compiler issues found).

## Decisions taken for the user (conservative)

- **Graphics API: OpenGL 4.5 core only**, through the host's loader.
  Vulkan, Metal and D3D12 backends are not written; the backend is one
  section of the header. macOS is not served.
- **Shokado/Bento: not a dependency.** It is alpha, larger than brayer,
  and its GLSL output marks every operation `precise`. The shader source
  hook lets a host use it.
- **No Blender download** on the shared machine (refused); the CPU
  reference integrator stands in for an external reference.
- **Fixed capacities** (`br_desc`): no allocation while running, at the
  cost of choosing sizes up front.

## Limits

- No skinning or morph targets; glTF cameras, sparse accessors and most
  KHR extensions are ignored. JPEG images need the host's decoder.
- Shadows: one sun (cascades), and spot and point lights sharing a 4x4
  atlas of 512-texel tiles (a spot takes one, a point light six): at most
  16 spots, or two point lights and four spots, per view.
- Transparent objects are sorted per object, not per triangle; no
  order-independent transparency.
- Textures are resampled into square power-of-two classes (256 to 2048);
  no compressed formats (BCn, ASTC, KTX2).
- Positions are 32-bit floats in world space (no camera-relative
  rendering): models far from the origin lose precision.
- Dropping meshes frees their GPU ranges but not their CPU copies kept for
  picking (they stay in the arena until it is reset).
- The CAD scene is triangle-bound on the Vega 3 (55 ms at 720p for 6.5M
  triangles with shadows and AO); there is no LOD generation and no GPU
  occlusion culling.

## Next

1. GPU-driven culling for very large models (compute culling with a
   hierarchical depth buffer) and simplified meshes for distant parts.
2. A larger or adaptive shadow atlas (tile size by screen coverage).
3. Cheaper shading for many lights (fewer, tighter clusters; light
   importance cut-off).
4. Compressed textures and a JPEG decoder in the hosted layer.
5. A Vulkan backend behind the same seam, with Bento-translated shaders.
6. The Blender Cycles comparison, if the user allows the download.
