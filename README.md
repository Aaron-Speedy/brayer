# brayer

A single-header C99 3D renderer for plant HMIs, CAD viewers and small
games, built for modest GPUs (the reference machine is an AMD Ryzen 3 3200U
with integrated Vega 3) and for pictures that are mostly still. When
nothing changes, a frame costs a fraction of a microsecond and no GPU work,
and the engine tells the host when it next needs to draw.

Version 1.4.0 (see `CHANGELOG.md`; the compatibility promise is at the
top of `brayer.h`).

A brayer is the printer's ink roller: it lays an even coat over every
surface before the sheet is pressed. Its siblings `galley` (HTML and CSS
layout) and `platen` (text input) are also parts of the press.

```c
#define BRAYER_IMPLEMENTATION
#define BRAYER_SDL               // the hosted layer, with a window (SDL3)
#include "brayer.h"

int main(void)
{
    br_engine *e = br_start("hello", 960, 600);   // window, engine, view
    if (!e) return 1;
    br_add(e, br_plane(e, 12, 12), br_paint(e, 0x8a8f96, 0.9f, 0),
           (br_v3){0, 0, 0});
    br_node box = br_add(e, br_box(e, (br_v3){1, 1, 1}),
                         br_paint(e, 0xe8853a, 0.4f, 0), (br_v3){0, 0.5f, 0});
    br_spin(e, box, (br_v3){0, 1.57f, 0});   // stated once, animated by brayer
    br_sun(e, (br_v3){-0.4f, -1, -0.3f});
    br_look(e, (br_v3){3, 2, 4}, (br_v3){0, 0.5f, 0});
    while (br_frame(e)) {}                   // sleeps while nothing moves
    br_end(e);
}
```

```sh
cc -std=c99 -O2 hello.c $(pkg-config --cflags --libs sdl3) -lm -ldl -lpthread
```

That is the short way: sensible defaults throughout (the rich look:
shadows, ambient occlusion, sky, bloom, refinement), every helper a few
lines of the full interface, and every handle it returns usable with the
rest. `br_start(0, w, h)` draws without a window, and `br_snap` writes the
picture to a PNG. The full interface takes descriptors where any zero is
a default, and leaves the window, the loop and the memory to the host:

```c
br_arena   a = br_newarena(1 << 20);         // or a fixed block of yours
br_engine *e = br_new(&a, 0, &(br_host){.glproc = load_gl});
br_node box = br_node_make(e, &(br_nodedesc){
    .mesh = br_box(e, (br_v3){1, 1, 1}),
    .mat = br_mat_make(e, &(br_matdesc){.color = br_rgb(0xd04020)})});
br_light_make(e, &(br_lightdesc){.kind = BR_SUN,
    .direction = {-0.4f, -1, -0.3f}, .intensity = 3, .shadows = 1});
br_view v = br_view_make(e, &(br_viewdesc){.width = 800, .height = 600,
    .features = BR_SHADOWS | BR_SKY});
br_view_set_camera(e, v, &(br_camera){.position = {3, 2, 4}}, 0);
br_move(e, box, BR_ROT, &(br_motion){.kind = BR_RATE,
    .rate = {0, 1.57f, 0}});

for (;;) {
    br_update(e, now());
    if (br_draw(e, v)) show(br_view_texture(e, v));
    sleep_until(br_wake(e));     // forever, once nothing moves
}
```

![A still life at sunrise, rendered by brayer](docs/gallery/stilllife.jpg)

*The still life from `examples/stilllife.c`, rendered offscreen at 1920x1080
([4K](docs/gallery/stilllife-4k.jpg)). On the Vega 3 it draws in about 50 ms a
frame at 1080p while the camera moves, then refines the still picture.*

## Demos

`examples/` has seven demos and a launcher that runs them all, with a
Ctrl+K command palette to switch demos and turn every view feature on and
off live, and a stats overlay (see `examples/README.md`):

```sh
python3 examples/fetch_assets.py && sh examples/build.sh
examples/build/launcher
```

| | |
|---|---|
| ![plant](docs/gallery/plant.jpg) Plant HMI: stated motion, labels, an alarm | ![viewer](docs/gallery/viewer-picked.jpg) CAD/glTF viewer: pick, isolate, section |
| ![showroom](docs/gallery/showroom.jpg) Materials under HDR light | ![alley](docs/gallery/alley.jpg) Night alley: lamps, fire, moving lights, fog |
| ![stress](docs/gallery/stress.jpg) 100,000 nodes and 1,000 cars | ![plot](docs/gallery/plot.jpg) Surface plot and a live bar chart |
| ![section](docs/gallery/viewer.jpg) A section through the drill press | ![palette](docs/gallery/palette.jpg) The command palette and stats |

Fly-through videos (1080p, 30 fps) are made by `tools/gallery.sh` into
`docs/gallery/full/`, which is not in git: they are 1 to 32 MB each.

## What it does

- **Physically based shading**: Filament's standard model, the glTF
  metallic-roughness materials (textures for base color,
  metallic-roughness, normals, occlusion and emission), triplanar mapping,
  alpha mask and blend, double-sided and unlit materials.
- **Lighting**: a sun with cascaded shadows, re-drawn only where something
  moved; up to hundreds of point and spot lights, clustered on the CPU, spot
  and point lights with cached shadow maps (an atlas of 16 tiles); an
  environment (procedural sky, uniform color, or HDR picture) for diffuse
  and specular image lighting.
- **Effects by feature bits**: ambient occlusion, bloom, height fog,
  outlines, an endless grid, sky background, depth prepass, and
  *refinement*: still pictures converge to a supersampled image, then
  drawing stops.
- **Motion as data**: speeds with soft limits, eased tweens, waves and
  keyframed paths on position, rotation, scale and tint. Replacing a motion
  glides into the new one with position and speed continuous.
- **Scene**: a node tree with per-node mesh, material, tint, flags and
  layers; meshes, shapes, lines; glTF 2.0 loading (meshes, materials,
  textures, node tree, animations).
- **Picking** against triangles on the CPU (no GPU readback), and
  projection of world points to pixels for 2D labels.
- **Fast**: all draws of a pipeline in one multi-draw-indirect call,
  per-object data in storage buffers, culling over Morton-ordered blocks of
  64 nodes, optional worker threads with bit-identical results.

## Composability

A view is configured by feature bits; each bit adds passes, and nothing
else is built. Views of one engine share the scene and may differ in every
feature.

| Feature      | Adds                                                   |
|--------------|--------------------------------------------------------|
| (none)       | one MSAA forward pass straight into the output         |
| `BR_SHADOWS` | the sun's cascades (dirty-rectangle updates)           |
| `BR_SKY`     | the environment as background                          |
| `BR_GRID`    | an endless anti-aliased ground grid                    |
| `BR_FOG`     | height fog, lit by the sun                             |
| `BR_HDR`     | an HDR target and a tone mapping pass                  |
| `BR_AO`      | a depth pass, half-size occlusion, a blur              |
| `BR_PREPASS` | depth first, then each pixel shaded once               |
| `BR_BLOOM`   | a quarter-size blur chain                              |
| `BR_OUTLINE` | a mask of outlined nodes, edges drawn in post          |
| `BR_REFINE`  | accumulation of jittered frames while the view is still |
| `BR_RICH`    | shadows, AO, sky, bloom, refine: `br_start`'s look     |

A lean HMI view is `BR_SHADOWS | BR_GRID`. A product viewer is
`BR_SHADOWS | BR_AO | BR_SKY | BR_REFINE`. A game is
`BR_SHADOWS | BR_AO | BR_SKY | BR_BLOOM | BR_FOG | BR_PREPASS`.

## Extending it

- **Material code**: `br_shader_make` takes GLSL for a surface function
  (after the material is read, before lighting) and a vertex function
  (after placement in the world). It is compiled into brayer's shaders and
  lit by brayer's lighting; materials pass it parameters. Toon shading, a
  pulsing alarm glow and flow along a pipe are a few lines each
  (`examples/shaders.c`, `docs/customizing.md`).
- **Passes**: `br_view_hook` runs a callback after the opaque pass, after
  the transparent pass, or after tone mapping, with the frame's GL
  framebuffer, depth texture and matrices.
- **Shader source hook**: `br_host.shader` sees every generated GLSL
  source and may replace it (a hand-tuned shader, a translation).
- **Host services**: the GL loader, diagnostics, and worker threads come
  from the host; the core allocates only from the arena it is given.
- **Backend seam**: every GPU call is in one section of the header, the
  place for a Vulkan or Metal backend.

## Documentation

- `brayer.h`: the reference. Design notes at the top, every function and
  field documented where it is declared.
- `docs/composing.md`: views, feature bits and their costs, profiles for
  HMIs, CAD and games, several views, motion.
- `docs/customizing.md`: materials, material code, pass hooks, picking
  and labels, host services, embedding in a window.
- `docs/performance.md`: budgets, measurements, knobs, how to measure.
- `docs/backend.md`: OpenGL requirements, threads and state, resources,
  WebGL 2 (the wasm build, its imports, what differs), where another
  backend goes.
- `web/`: brayer in a browser: `web/brayer-webgl.js` (the page's one
  script), a gallery (`web/index.html`), the test scenes' page and the
  browser test.
- `STATUS.md`: the 1.0 checklist, measurements, limits, what is next.
- `notes/research.md`: what the best renderers do, and what brayer takes.

## Building and testing

The header needs C99, `<math.h>` and `<string.h>`; it compiles cleanly
with `-std=c99 -pedantic -Wall -Wextra`. C++11 code can include the
interface; compile the implementation as C. The hosted layer needs POSIX
(`-D_POSIX_C_SOURCE=200809L`), pthreads, and `libEGL.so.1` at run time
(loaded with `dlopen`; no link flags). Code that fills brayer's
descriptors partly (as intended: zero is the default) should build with
`-Wno-missing-field-initializers` under clang's `-Wextra`.

```sh
./run.sh          # the release check: gcc, clang and avcc builds, ASan and
                  # UBSan, GPU image tests, fuzz corpus replay
./run.sh quick    # the fast loop: avcc builds of the tests
python3 tools/embed.py   # after editing shaders/: check and embed them
python3 tools/seeds.py   # regenerate the fuzz seeds
python3 bench/compare.py bench/baseline-vega3.txt run.txt   # regressions
```

Tests render headless (EGL surfaceless); nothing opens a window.

## Layout

| Path                 | What                                            |
|----------------------|-------------------------------------------------|
| `brayer.h`           | the library                                     |
| `shaders/`           | GLSL sources, embedded into the header          |
| `docs/`              | the guides                                      |
| `tests/core.c`       | CPU tests: motion, tree, picking, limits, churn |
| `tests/render.c`     | GPU tests: goldens, reference, options, idle    |
| `tests/scenes.h`     | the test and benchmark scenes                   |
| `tests/golden/`      | golden images                                   |
| `bench/`             | benchmarks, the Vega 3 baseline, comparison     |
| `fuzz/`              | the parsers' fuzz target, seeds and corpus      |
| `tools/`             | shader embedding, fuzz seeds, the gallery       |
| `examples/`          | demos, a launcher, their small framework        |
| `docs/gallery/`      | pictures rendered by the demos                  |
| `notes/research.md`  | research behind the design                      |

## License

The Unlicense: brayer is in the public domain (see `LICENSE`), except the
PNG inflate in the optional hosted layer, which is derived from Mark
Adler's puff and keeps its zlib license (permissive; its notice is in the
header). `THIRD-PARTY.md` records it and credits the published methods
brayer implements. No third-party assets are distributed.
