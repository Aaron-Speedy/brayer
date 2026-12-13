# Brayer examples

Demos of Brayer, from a twenty-line spinning cube to a plant HMI, a CAD
viewer and a scene made only to be beautiful. Each is one small C file; all
but `hello_cube.c` share `common/app.h`, a small framework that is not
part of Brayer: an SDL3 window, mouse orbit, a Ctrl+K command palette, a
stats overlay, text (stb_truetype, a system font), labels over the 3D
picture, HDR and glTF loading (stb_image for JPEG), and offscreen
screenshots, videos and benchmarks. `hello_cube.c` uses the hosted
layer's own small window instead (`br_start` and `br_frame`, with
`BRAYER_SDL` defined); the core of `brayer.h` never sees SDL.

```sh
python3 examples/fetch_assets.py   # once: CC0 models, HDRIs, textures, stb
sh examples/build.sh               # into examples/build/
examples/build/launcher            # every demo; Ctrl+K to switch
```

Each demo also builds alone (`examples/build/plant` and so on).
`hello_cube.c` needs nothing but SDL3:

```sh
cc -std=c99 -O2 examples/hello_cube.c $(pkg-config --cflags --libs sdl3) -lm -ldl -lpthread
```

## The demos

| Demo | What it shows |
| --- | --- |
| `hello_cube.c` | The smallest program: `br_start`, a cube on a floor, a sun, a stated rotation, `br_frame`. |
| `shaders.c` | Material code: toon shading, a pulsing alarm glow and flow through a pipe, each a few lines of GLSL. |
| `stilllife.c` | Something beautiful: a still life at golden hour, an HDR sky whose sun is taken out into a real shadowing light, contact shading, color grading, refinement, a slow camera path. |
| `plant.c` | An industrial HMI: a packing line whose every state is stated motion (rollers, cartons, tank levels, fans), labels reading the same motion the picture shows, an alarm as an outline and a pulsing tint, picking. Stop the line and frames stop: idle costs nothing. |
| `viewer.c` | A CAD and glTF viewer: open any .gltf or .glb, orbit, pick parts, isolate one, cut a section (custom surface code fills the cut with a cap color), small-feature culling, a turntable. |
| `showroom.c` | Materials under four HDR environments: bronze, brass, ceramics, and a metalness and roughness sweep. |
| `alley.c` | A game-like night scene: lamps, lit windows, a flickering fire and twelve drones, each a moving point light; shadows from point lights, fog, bloom, a looping camera path. |
| `stress.c` | A city of 100,000 nodes and a thousand cars on stated paths: instancing, block culling, small-feature culling. |
| `plot.c` | A color-mapped surface plot (vertex colors, line axes) and a live bar chart whose bars tween to each new set of values. |
| `launcher.c` | All of the above in one window. |

## Keys

Ctrl+K opens the command palette: type to filter, Up and Down to choose,
Enter to run, Esc to close. From it: switch demos, turn each view feature
on and off (shadows, ambient occlusion, bloom, fog, outlines, refinement,
sky, grid, HDR, prepass), choose anti-aliasing, render scale, tone mapping
and exposure, and run the demo's own commands. Ctrl+H shows or hides the
stats overlay (CPU and GPU milliseconds a frame, nodes drawn and culled,
idle or not), Ctrl+R returns the camera, Ctrl+S saves a screenshot, F11 is
full screen, Ctrl+Q quits. Left drag orbits, right drag pans, the wheel
zooms, a click picks. There are no single-letter shortcuts.

## Offscreen

Every demo renders without a window too (headless EGL), for screenshots,
videos and measurements:

```sh
examples/build/launcher --demo stilllife --shot still.png --size 3840x2160 --at 7
examples/build/launcher --demo stilllife --video still.mp4 --seconds 24 --fps 30
examples/build/launcher --demo plant --bench --size 1920x1080 --frames 300
examples/build/viewer model.glb --shot part.png --pick 0.5,0.45 --do "isolate"
```

`--at` is the time in seconds the picture is taken at; still pictures wait
for refinement to finish. `--zoom k` moves the camera k times as far out
(as the wheel does). `--do` runs the first palette command matching
its words; `--pick x,y` clicks at fractions of the picture; `--ui` draws
the overlay into the picture and `--palette words` the palette as well.
Videos are piped to ffmpeg (libx264).

## Assets

Everything fetched is CC0 from [Poly Haven](https://polyhaven.com) (models,
HDRIs, textures), plus stb_image and stb_truetype (public domain or MIT).
None of it is in git; `fetch_assets.py` lists each item and
`../THIRD-PARTY.md` records them.
