# Status

Version 1.7.0 on branch `firstpic`, 1.6.0 on master (`v1.0.0` to `v1.6.0`
are tagged). Every number here is measured; the commands that repeat them
are in `docs/performance.md`.

## 1.7.0 (the first picture)

- [x] Why it was slow, measured (`web/shots.mjs`, the browser's CPU time
      by process; `?trace` lists programs and blocking queries): sync
      queries waited behind compiles in Chromium's GPU process (one 4.5 s);
      the GPU process compiled one program at a time; the lit program cost
      0.5 s on Mesa (texture reads multiplied by inlining and unrolling);
      20 programs where 15 do.
- [x] A preview from a small program while the rest compile; the full
      picture identical to before (native tests, both profiles; the web
      goldens).
- [x] Cold first pictures (best of three, load 25 to 30): pump station
      5.2 s to 1.3 s, materials 2.3 to 1.75, valve 2.4 to 2.2, material
      code 5.0 to 1.0, assembly 2.4 to 0.85. Not yet under 1 s in every
      scene on this loaded machine: the page and module take 0.3 to 0.6 s
      before brayer begins a program (the valve waits for its glTF too).

## 1.6.0 (the web, widely)

Measured on vigor (UHD 620, Mesa; headless Chromium with ANGLE on the
GPU, and Firefox), with the machine's load average at 20 to 30: times
here move by 2x from run to run, so each is a range of runs.

- [x] Reach (`docs/backend.md`, "Reach"): what 99.97% of WebGL 2
      browsers have is enough; half-float targets where float ones are
      missing (the same picture, tested in Chromium), and every optional
      extension's absence tested at once ("bare": no clip control, depth
      clamp, multi-draw or parallel compiles: mean 0.009 to 0.044 of 255
      against the goldens). Fixed on the way: without clip control
      Firefox drew nothing in 1.5 (`br__main`, reserved in GLSL ES).
- [x] A lost context (`br_gpu_lost`, `br_gpu_restore`): restored
      pictures equal to the never-lost ones to the bit, natively (GL 4.5
      and GLES3) and in both browsers.
- [x] WEBGL_multi_draw: the same pictures to the bit with it and
      without; draw calls in the test scenes: cad 30 to 10, game 36 to
      19, shaders 52 to 32 (Firefox has no multi-draw: the old counts).
      2,000 separate parts (`BENCH=1 node web/test.mjs`), Chromium: 1,025
      calls to 2; CPU time submitting 2.5-2.8 ms to 1.5-2.6 ms; the frame
      (read back each time, on this loaded machine) within the noise.
- [x] The first picture (`br_view_warm`; `?nowarm` for without): every
      program begun at once, the page never frozen; blended batches no
      longer build shadow programs. Chromium, ms, warm against not (two
      runs each): cad 498/685 vs 771/533, game 1582/1974 vs 3144/1485,
      shaders 8159/11885 vs 16066/6504; 1.5's were 1782, 2936, 14226.
      Firefox (no parallel compiles): game 3335/2194 vs 4126/2017,
      shaders 1846/2420 vs 5939/1593; 1.5: 4009 and 5224. On this machine
      the compiler threads share eight cores with load 20, so the gain
      is not resolved by these numbers; the page staying responsive is.
- [x] The gallery (`web/index.html`, `docs/gallery/web-*.jpg`),
      `web/shots.mjs`: desktop 1280x800 at High, phone 412x915 at 2.625
      with the CPU slowed 4x at Medium (the GPU stays the UHD 620's).
      First pictures 0.8 to 4.1 s (the plant 11.7 s in one run: compile
      contention), frames 28 to 54 ms median while turning under load.
- [x] Tests: `web/test.mjs` 60 checks, the gallery's five scenes per
      browser (start, draw, move, pictures arrive, no diagnostics);
      `tests/render.c` lost/restore and warm checks on both profiles.

## 1.5.0 (WebGL 2)

- [x] The GLES3 profile and the wasm build (avcc, `web/build.sh`);
      `web/brayer-webgl.js`, 76 imports. Nine scenes in headless Chromium
      (ANGLE on the UHD 620; also SwiftShader) and Firefox against the
      native goldens: mean 0.005 to 1.0 of 255, every check passing;
      the canvas within 1 of the view.
- [x] The GLES3 profile on the desktop context, with and without clip
      control and depth clamp (`run.sh`): every golden within tolerance.
- [x] Frame times, browser against native (`web/demo.c` both ways:
      512x320, each frame forced, the best of five runs of 30, the last
      read back; UHD 620, the machine busy, load about 20 on 8 threads):

      | scene    | native GL 4.5 | Chromium (ANGLE) | Firefox |
      |----------|---------------|------------------|---------|
      | hello    | 2.87 ms       | 4.97 ms          | 9.13 ms |
      | spheres  | 2.05          | 3.54             | 4.67    |
      | features | 2.99          | 5.05             | 5.80    |
      | line     | 1.94          | 5.05             | 6.03    |
      | cad      | 4.25          | 8.43             | 10.07   |
      | game     | 3.93          | 6.76             | 8.50    |
      | studio   | 2.90          | 5.25             | 7.43    |
      | shaders  | 2.63          | 5.50             | 5.30    |

      The first picture (engine, scene, shader compiles) takes 0.4 to 4 s
      in a browser, most of it compiling programs.
- [ ] `webglcontextlost`; WebGPU; `WEBGL_multi_draw` (one call a
      pipeline where the browser has it).

## 1.4.0

- [x] Simple: the example scene (floor, turning box, bobbing metal
      sphere, spinning torus, sun, sky, a window and a `--png` mode) went
      from 118 lines to 27 (`br_start`, `br_add`, `br_paint`, `br_spin`,
      `br_bob`, `br_sun`, `br_look`, `br_frame`, `br_snap`, `br_end`);
      `hello_cube.c` from 53 to 20. Additions only: every 1.3 program
      builds and runs unchanged.
- [x] The torus: wound inside out since 1.0. Found by rendering it close
      up (dark pinched spots on the inner ring, a streak on the outer
      edge: the inside of the far wall, lit from behind) and confirmed by
      the new shape check in `tests/core.c`, which fails on the old order
      (torus: wound outward 0) and passes on every shape now.
- [x] The default look: the default sky rebalanced (27 percent of the
      sun's light on the ground, was 44; less blue), its ground fading
      into haze; `BR_RICH` for `br_start`. Under picture environments
      nothing changed (the showroom, still life and plant demos draw as
      before). PBR checked by the existing reference test (Monte Carlo,
      mean 0.59 of 255) and white furnace (0 of 255) after the change.
- [x] Material code: helpers for the sun and environment; time-driven
      code keeps drawing; toon, alarm and flow examples, compiled and
      drawn headless. `run.sh` builds the `BRAYER_SDL` implementation and
      both SDL examples, pedantic, under gcc and clang.
- [x] `br_frame` tested through SDL's offscreen video driver (no display):
      30 frames drawn while a cube turns, 0 after a quit event; `br_start`
      one at a time; again after `br_end`.

## 1.3.1

- [x] SDL3's accelerated window surface after `br_hostgl_current`
      (Core3): reproduced headless (SDL's offscreen driver, forced
      `opengl` surface). Not shared state: SDL caches its current
      context, so its present runs in brayer's context, fails there
      (`GL_INVALID_OPERATION`), and leaves `UNPACK_ROW_LENGTH` set; the
      error was then blamed on `br_draw`. The host gives SDL its context
      back (`SDL_GL_MakeCurrent(window, NULL)`): no errors, pictures
      identical. Brayer clears and reports stray errors once and resets
      the pixel store it relies on. Tested: an error and a skewed pack
      and unpack state left in brayer's context give the same picture and
      one diagnostic (render: 67 checks; the same test on 1.3.0 fails 10).

## 1.3.0

- [x] `br_hostgl_current`; the current context checked (a sentinel
      buffer of a size no one else uses: two state queries, only when a
      frame will be drawn). Tested with a second, non-sharing context
      full of buffers with brayer's names: nothing drawn, one diagnostic,
      the same picture once brayer's context is current again. Idle
      frames: 1.22 us against 1.20 us in 1.2.0 (vigor, UHD 620).

## 1.2.0

- [x] `br_view_read_begin` and `br_view_read_end` (asynchronous readback,
      asked for by Core3's view3d box), an addition only. Tested: the
      same bytes as `br_view_read`; each picture once, in order, the last
      always; a copy begun before a resize dropped; a heavy frame asked
      for at once is not there yet and the answer takes under 1 ms.
- [x] `run.sh` passes (CPU 54 checks, GPU 62) on Renoir; avcc on vigor.
- [x] Measured (`bench readback`, a turning cube, pictures shown a
      second, `br_view_read` against begin/end):

      | GPU              | 1920x1080   | 800x600     |
      |------------------|-------------|-------------|
      | Intel UHD 620    | 67 to 110   | 189 to 375  |
      | AMD Renoir       | 45 to 146   | 124 to 215  |
      | AMD Vega 3       | 41 to 79    | 83 to 124   |

## The 1.1.0 release checklist

1.0 is done (below). 1.1 adds to it without breaking it:

- [x] Compatible with 1.0: additions only (grading fields, camera paths,
      `br_mat_get`, `br_light_get`, `br_node_child`, `br_node_next`); no
      signature, field order or meaning changed; `BRAYER_VERSION` 1.1.0.
- [x] Fixes, each with a test that fails without it: the refinement NaN;
      the blurred picture background (bands at 0.7 degrees must keep
      their contrast); the sky breaking up far from the origin (the sky
      from 1 km to 1000 km out must not change).
- [x] Every addition in the header and the guides (`docs/composing.md`:
      camera paths, the tree, reading back; `docs/customizing.md`:
      grading, picture environments), the guides' C compiled.
- [x] `run.sh` passes: gcc, clang, avcc 1.1; CPU tests (54 checks) and
      GPU tests (53 checks) under the sanitizers; the fuzz corpus.
- [x] Examples: seven demos and a launcher (`examples/`), CC0 assets
      fetched, not committed (`THIRD-PARTY.md`); a gallery rendered
      offscreen (`docs/gallery/`); each demo measured on the Vega 3.
- [x] The 1.0 benchmark scenes on the Vega 3 against `v1.0.0`, back to
      back on panel-shop-3 at 1920x1080: no regression. GPU: line 9.83 to
      9.98 ms, line-rich 18.97 to 18.93, cad 79.1 to 73.6, game 43.5 to
      39.2. CPU draw, three alternating runs: line 0.306 to 0.282 ms,
      line-rich 0.485 to 0.483 (a single run's +24% was noise). The HMI
      loop's CPU over 20 s: 461 to 442 ms. (panel-shop-3 reads about 12%
      slower on the GPU than panel-shop-1, where the baseline was taken.)
- [x] Tag `v1.1.0`.


## The 1.0 checklist

Scope:

- [x] One renderer whose passes are chosen by feature bits: shadows (sun
      cascades, spot and point light atlas), AO, bloom, fog, outlines,
      grid, sky, HDR, prepass, refinement.
- [x] Physically based materials (glTF metallic-roughness), textures,
      alpha modes, unlit, triplanar, material code, lines, shapes.
- [x] Motion as data on four channels, continuous blends, `br_wake`.
- [x] Picking, ray casts, projection; glTF 2.0 load and unload; PNG.
- [x] Every resource can be dropped and its memory reused (meshes,
      textures, materials, shaders, nodes, lights, views, animations,
      glTF models); a churn test holds the arena flat.
- [x] No stubs, TODOs or demo-only paths; nothing experimental shipped
      (the AgX tone mapper, of uncertain provenance, was removed).

API:

- [x] Version macros (`BRAYER_VERSION`, `_MAJOR`, `_MINOR`, `_PATCH`,
      `_NUMBER`) and a compatibility promise at the top of `brayer.h`.
- [x] Reviewed for naming (`noun_make`, `noun_set`, `noun_drop`),
      consistency (zero takes the default in every descriptor),
      composability and the simple case: a lit, shadowed, animated scene
      is 15 lines (the header's example, compiled and run).
- [x] The loader type is a function pointer (`br_glproc`), so the whole
      library is ISO C99; the interface also compiles as C++11.

Documentation:

- [x] The header: design notes, every function and field documented.
- [x] README with a quick start; `docs/composing.md`,
      `docs/customizing.md`, `docs/performance.md` (budgets and
      measurements), `docs/backend.md`; `CHANGELOG.md`; limits below.
- [x] Examples in the docs compiled and run.

Release engineering:

- [x] One runner, `run.sh`: gcc, clang and avcc builds; pedantic C99 with
      `-Wall -Wextra -Werror` for the interface, the implementation (with
      and without the hosted layer) and the benchmark; CPU tests under
      ASan and UBSan with gcc and clang; GPU image tests under UBSan; the
      fuzz corpus replayed under ASan and UBSan.
- [x] Image-diff tests against goldens with tolerances, a CPU reference
      integrator, a white furnace, exact display colors, and checks of
      every option (48 checks at 1.0, 53 now); CPU tests (44 at 1.0, 54 now).
- [x] Fuzzed loaders (glTF, GLB, JSON, accessors, animations, PNG,
      inflate) with allocation failure injection; seeds and corpus
      checked in, made from brayer's own inputs.
- [x] Vega 3 performance recorded (`bench/baseline-vega3.txt`) with a
      comparison script that flags regressions (`bench/compare.py`).
- [x] License: the Unlicense (`LICENSE`); the one derived part (inflate,
      from puff, zlib license) recorded in `THIRD-PARTY.md` with its
      notice kept.

## Measurements

Reference machine: panel-shop-1, AMD Ryzen 3 3200U, Radeon Vega 3
(radeonsi, Mesa 26.2.5), 5.7 GiB, headless EGL; 3 worker threads. Means
over 200 frames of motion after 30 warm-up frames. GPU time from timer
queries; wall time includes `glFinish` every frame. Recorded in
`bench/baseline-vega3.txt`.

| Scene                | Size      | GPU ms | wall ms | CPU draw ms |
|----------------------|-----------|-------:|--------:|------------:|
| line (lean HMI)      | 1280x720  |   5.07 |    5.89 |        0.33 |
| line-rich            | 1280x720  |   8.27 |    9.35 |        0.52 |
| cad (100k parts)     | 1280x720  |  53.8  |   65.5  |       10.7  |
| game (256 lights)    | 1280x720  |  19.9  |   23.0  |        2.1  |
| line (lean HMI)      | 1920x1080 |   8.74 |    9.74 |        0.42 |
| line-rich            | 1920x1080 |  16.5  |   17.8  |        0.69 |
| cad (100k parts)     | 1920x1080 |  68.4  |   80.8  |       11.5  |
| game (256 lights)    | 1920x1080 |  38.4  |   41.6  |        2.1  |

- **line**: a plating line (40 tanks, rails, two hoists and a shuttle on
  `br_move`, labels, walkway lines), `BR_SHADOWS | BR_GRID`, 4x MSAA.
  While hoists move, only the shadow-map rectangles they cover are
  redrawn (0.3 to 0.7 ms).
- **line-rich** adds AO, sky, outlines, bloom and refinement.
- **cad**: 100,000 parts (6.5 to 7.1 million triangles drawn), orbiting
  camera (every cascade redrawn every frame), shadows, AO, outline,
  refinement, small-feature culling at 2 px. Triangle-bound.
- **game**: 2,000 textured, normal-mapped objects of 200 materials, 256
  wandering point lights, a sun, fog, bloom, AO, depth prepass.

**Idle**: 0.16 to 0.40 microseconds of CPU per `br_update` + `br_draw`
once nothing moves, no GPU work, `br_wake` = +infinity, in every scene.

**HMI duty cycle** (`bench hmi-loop`, 1080p, 20 s, one hoist move of
about 4.5 s, the host sleeping until `br_wake`): 410 frames, 422 wakeups,
461 ms of process CPU (2.3% of one core) including shader compilation;
panel-shop-2 gives the same (405 frames, 477 ms).

**Memory**: process RSS 168 to 181 MiB, most of it the Mesa driver; the
engine's arena for 120k nodes is about 40 MiB (`br_footprint`). GPU memory
217 to 404 MiB, mostly the geometry buffers the benchmark asks for (64 MiB
of vertices, 64 MiB of indices) and the views' targets.

**Optimization history** (same scenes): CAD CPU per frame from 33 ms to
11 ms; lean HMI shadow pass from 4.1 ms to 0.7 ms; bloom from 5.3 ms to
2.4 ms (1080p); 256-light clustering from 4 ms to under 1 ms.

**The demos** (`examples/`, `launcher --bench`, 1920x1080, means over
300 frames of motion after 30 warm-up frames, wall time with `glFinish`):

| Demo      | GPU ms | wall ms | CPU ms | drawn  | triangles |
|-----------|-------:|--------:|-------:|-------:|----------:|
| stilllife |   49.5 |    51.0 |   0.73 |     27 |     0.14M |
| alley     |   54.7 |    56.5 |   0.98 |    148 |     0.18M |
| plant     |   24.1 |    25.7 |   0.78 |    122 |     0.06M |
| showroom  |   23.2 |    24.5 |   0.65 |     44 |     0.11M |
| stress    |   24.8 |    36.3 |  10.6  | 55,177 |     0.97M |
| plot      |   12.0 |     6.7 |   0.33 |     99 |     0.02M |
| viewer    |   23.4 |    25.8 |   0.51 |     13 |     0.06M |

The viewer is measured turning (its turntable); left alone it draws
nothing (17 frames in 330: the refinement of the still picture, then
idle). The plot's wall time is below its GPU time because it is idle
between data updates. The viewer row and these were taken with the
machine under other load (load average 20), so they read high: still life
at 1280x720 32 ms, at 3840x2160 179 ms.

The still life is the slowest picture per pixel: textured surfaces
overlapping in depth, 2048 shadows close in, AO and bloom. Two changes for
it: a depth prepass (the main pass from 86 to 20 ms) and triplanar
textures reading only the projections that matter (the floor and walls
from three samples to one); with a 2048 shadow map instead of 4096, 117
ms became 49 ms. Still frames are refined afterwards, so the hero pictures
cost nothing more to look at once the camera stops.

**The picture background** (1.1) is drawn from the environment picture
itself rather than the 128-texel lighting cube: on the Vega 3 it adds 0.8
to 1.3 ms to the opaque pass at 1080p where the sky fills much of the
screen (A/B on panel-shop-3: still life 23.6 to 24.8 ms, showroom 13.5 to
14.3 ms), and 85 MiB of GPU memory for a 4096x2048 picture with mips.

## Image quality

- **Against brute force**: `tests/render.c` integrates the same model
  (Filament's BRDF with multiple-scattering compensation) under the sky
  by Monte Carlo on the CPU, 20,000 samples a point on true spheres, and
  compares the GPU's real-time shading: mean difference 0.60 of 255 in
  8-bit sRGB, worst point 4.4, across roughness for dielectrics and
  metals.
- **White furnace**: white metals in a white world are 255 at every
  roughness.
- **Across GPUs**: goldens made on Intel UHD 620 (iris) match the Vega 3
  (radeonsi) within a mean of 0.06 to 0.38 of 255, under 0.07% of pixels
  off by more than 24, on both panel-shop machines.
- **Display colors**: unlit colors and the background within 1 of 255 of
  the sRGB value given, in the direct and HDR paths, and through a host
  framebuffer.

Not done: a comparison with Blender Cycles (downloading Blender to the
shared machine was refused by the permission system; the CPU reference
stands in).

## Correctness

- ASan and UBSan, gcc and clang, over the CPU tests and the fuzz corpus;
  UBSan over the GPU tests: clean.
- Fuzzing on core-customs (libFuzzer, ASan, UBSan; small fixed arenas,
  chosen by each input's first byte, for allocation failure): the release
  campaign, on the 1.0 code from brayer's own seeds (`tools/seeds.py`),
  ran 537,000 inputs on 4 workers and reached 4,818 coverage edges, with
  no crashes, leaks or undefined behaviour; earlier campaigns of 5.7
  million inputs on development builds found nothing either. Seed
  coverage was checked with llvm-cov: every line of `br_gltf_load`,
  `br_gltf_drop` and `br_raycast` is reached, and all but 2 of
  `br_png_decode`. The merged corpus (1,197 inputs, 18 MiB) is checked in
  and replayed by `run.sh`. The campaign ran 8 minutes of its planned 45:
  the session's wall clock could not wait longer, and coverage had
  levelled off.
- Determinism: identical pixels for identical input; identical results
  with 0 or 4 worker threads.
- avcc builds every test and gives the same results as gcc; one avcc
  diagnostic issue (a fatal error labelled "warning") was reported.

## Decisions taken

- **OpenGL 4.5 core only**, through the host's loader; other backends
  would replace the header's backend section (`docs/backend.md`).
- **Shokado/Bento not a dependency** (alpha, larger than brayer, its GLSL
  marks every operation `precise`); the shader source hook admits it.
- **Fixed capacities** (`br_desc`): no allocation while running beyond
  recycled blocks.

## Limits

- glTF: no skins, morph targets, sparse accessors, cameras, or KHR
  extensions other than emissive strength and unlit; JPEG images need
  the host's decoder (the hosted layer reads PNG).
- Shadows: one sun; spot and point lights share 16 atlas tiles (a spot
  takes one, a point light six).
- Transparency is sorted per object; no order-independent transparency.
- Textures are resampled into square classes of 256 to 2048 texels; no
  compressed formats.
- Positions are 32-bit floats in world space: models far from the origin
  lose precision.
- No level-of-detail generation and no GPU occlusion culling: very large
  models are triangle-bound on integrated GPUs.
- OpenGL 4.5 only: no macOS, no OpenGL ES or WebGL.

## Next (after 1.0)

1. GPU culling with a depth pyramid, and simplified meshes for distant
   parts, for very large models.
2. Fewer, tighter light clusters and a light importance cut-off.
3. Compressed textures and a JPEG decoder in the hosted layer.
4. A Vulkan backend behind the same seam, with Bento-translated shaders.
5. The Blender Cycles comparison, if the user allows the download.
