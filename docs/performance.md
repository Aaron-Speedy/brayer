# Performance

Brayer is built for integrated GPUs and for pictures that are mostly
still. This page gives the budgets it is held to, the measurements, and
the knobs.

## Budgets

On the reference machine (AMD Ryzen 3 3200U, Radeon Vega 3, Mesa radeonsi,
5.7 GiB), for 1080p output:

| Budget                                   | Target      | Measured          |
|------------------------------------------|-------------|-------------------|
| idle frame (nothing changed): CPU        | under 1 us  | 0.16-0.40 us      |
| idle frame: GPU                          | none        | none              |
| lean HMI view while parts move: GPU      | under 10 ms | 8.75 ms           |
| lean HMI view: CPU per frame             | under 1 ms  | 0.42 ms           |
| rich HMI view while parts move: GPU      | under 20 ms | 16.7 ms           |
| HMI duty cycle (20 s, one move): CPU     | under 5%    | 2.3% of one core  |
| 100k-node CAD model: CPU per frame       | under 15 ms | 11.6 ms           |

The numbers come from `bench/bench.c` (see "Measuring" below); the full
recorded run is `bench/baseline-vega3.txt`.

## Why idle is free

Motion is data the engine evaluates, not positions the app pushes. The
engine therefore knows when nothing will change: `br_draw` compares a
version number and the camera and returns 0 without touching the GPU, and
`br_wake` returns +infinity. A host loop that sleeps until `br_wake` draws
nothing at all when the plant is still.

## Where the time goes, and the knobs

- `msaa` (1, 2, 4, 8): edge quality against bandwidth; 4 is the default.
- `scale` (0.1 to 2): render size against output size; below 1 saves
  fill on slow GPUs.
- `shadow_size`, `cascades`: shadow sharpness against memory and fill.
- `shadow_distance`: how far shadows reach (0 fits the scene).
- `min_pixels`: skip nodes smaller than this on screen (CAD).
- `BR_PREPASS`: shade each pixel once; worth it with many lights, costs a
  depth pass.
- `BR_REFINE`, `refine_frames`: quality of still pictures against the
  frames spent after motion.
- `br_host.workers`: CPU passes on several threads.
- `br_desc` sizes: memory taken up front (the geometry buffers dominate
  GPU memory).

What scales with what:

- **Static scenes** cost a culling test per node per frame drawn, streamed
  through packed records in Morton order and taken or left 64 at a time.
  Nothing is uploaded unless it changed.
- **Moving nodes** cost a world matrix and a 64-byte upload each, and in
  shadows only the shadow-map rectangle they covered and cover is redrawn.
- **Shading** dominates small scenes at high resolution; the lean path
  (no HDR target) is the cheapest.
- **Triangles** dominate large models: every shadow cascade redrawn draws
  its casters again. Fewer cascades or `min_pixels` help.
- **Lights** cost per pixel per light in its cluster; `range` keeps
  clusters short.

## Measuring

```sh
gcc -std=c99 -D_POSIX_C_SOURCE=200809L -O2 -o bench bench/bench.c \
    -lm -lpthread -ldl
BR_THREADS=3 ./bench all 1920 1080 200 > run.txt
./bench hmi-loop 1920 1080 >> run.txt
python3 bench/compare.py bench/baseline-vega3.txt run.txt
```

`compare.py` lists every scene's GPU, wall and CPU means beside the
baseline and marks changes over 10%. GPU times come from timer queries
read back three frames later (never waited for); wall times include
`glFinish` each frame, so CPU and GPU are not overlapped as they would be
in an application.
