# Composing capabilities

A brayer engine holds one scene; views draw it. Each view chooses its own
capabilities with feature bits, and only the passes those bits need are
built and run. Two views of one engine can differ in every feature.

## The pieces

| Piece    | Made with          | What it is                                   |
|----------|--------------------|----------------------------------------------|
| engine   | `br_new`           | the scene, the GPU objects, fixed capacities |
| mesh     | `br_mesh_make`     | geometry, uploaded once (also shapes)        |
| texture  | `br_tex_make`      | a picture for materials                      |
| material | `br_mat_make`      | how a surface looks                          |
| shader   | `br_shader_make`   | your GLSL, run inside brayer's shading       |
| node     | `br_node_make`     | a place in the tree, optionally drawing      |
| light    | `br_light_make`    | sun, point or spot, optionally shadowed      |
| view     | `br_view_make`     | a camera, a size, feature bits, an output    |
| motion   | `br_move`          | how a node's channel changes over time       |

Every descriptor is zero-initialized by default and every zero takes a
documented default, so a compound literal names only what differs:

```c
br_mat red = br_mat_make(e, &(br_matdesc){.color = br_rgb(0xd04020)});
```

## Feature bits

| Bit          | Passes added                    | GPU cost, Vega 3, 1080p   |
|--------------|---------------------------------|---------------------------|
| none         | one MSAA forward pass           | the base                  |
| `BR_SHADOWS` | sun cascades; light atlas       | 0.3-0.7 ms moving, 0 still |
| `BR_GRID`    | an anti-aliased ground grid     | about 0.5 ms              |
| `BR_SKY`     | the environment as background   | about 0.3 ms              |
| `BR_FOG`     | height fog in the shading       | small                     |
| `BR_HDR`     | HDR target, tone mapping resolve | about 1.5 ms             |
| `BR_AO`      | depth pass, occlusion, blur     | about 2 ms + depth pass   |
| `BR_PREPASS` | depth first, shading once      | a depth pass; less shading |
| `BR_BLOOM`   | quarter-size blur chain         | about 2.4 ms              |
| `BR_OUTLINE` | outline mask, edges in post     | about 0.5 ms              |
| `BR_REFINE`  | accumulation while still        | frames only while refining |

`BR_AO`, `BR_BLOOM`, `BR_OUTLINE`, `BR_REFINE` and a render `scale` other
than 1 imply `BR_HDR`. Measured costs are in `docs/performance.md`.

## Profiles

These are starting points; every bit is independent.

- **The rich look** (`BR_RICH`: `BR_SHADOWS | BR_AO | BR_SKY | BR_BLOOM |
  BR_REFINE`, since 1.4): what `br_start` gives, the good-looking
  default for a scene that has no reason to be lean.

- **Lean HMI** (`BR_SHADOWS | BR_GRID`, 4x MSAA): one forward pass, exact
  display colors, shadows redrawn only where parts move. 8.8 ms a frame at
  1080p on the Vega 3 while hoists move, nothing when still.
- **Rich HMI or product viewer** (`BR_SHADOWS | BR_AO | BR_SKY |
  BR_OUTLINE | BR_REFINE`): soft contact shading, selection outlines, and
  still pictures that converge to supersampled quality.
- **CAD** (`BR_SHADOWS | BR_AO | BR_OUTLINE | BR_REFINE`, `min_pixels` 1
  to 2): small-feature culling keeps 100k-part assemblies interactive;
  refinement makes the still view crisp.
- **Game** (`BR_SHADOWS | BR_AO | BR_SKY | BR_BLOOM | BR_FOG |
  BR_PREPASS`): many lights shaded once per pixel, bloom, fog.

## Several views

Views share the scene, materials and GPU geometry; each owns its targets
and shadow maps. Typical uses: an overview and a close-up, a main view and
a small picture-in-picture, the same scene at two qualities. `layers`
restricts a view to nodes whose `layers` share a bit with it (for example
a debugging overlay seen in one view only).

```c
br_view overview = br_view_make(e, &(br_viewdesc){.width = 1280, .height = 720,
    .features = BR_SHADOWS | BR_GRID});
br_view detail = br_view_make(e, &(br_viewdesc){.width = 480, .height = 360,
    .features = BR_SHADOWS | BR_AO | BR_REFINE | BR_OUTLINE});
```

`br_draw` draws a view only when what it shows changed (or it is
refining), so a second view that nothing changed in costs nothing.

## Output

A view draws into its own sRGB texture (`br_view_texture`) for the host
to composite, or, with `to_framebuffer`, into a framebuffer of the host's.
`br_view_read` copies the picture to memory for screenshots and tests.

## Motion

State motion once; the engine evaluates it every frame and knows when it
ends:

| Kind        | Use                                                    |
|-------------|--------------------------------------------------------|
| `BR_HOLD`   | stay (a value set at a future time)                    |
| `BR_TWEEN`  | go to a value over a duration, eased                   |
| `BR_RATE`   | move at a speed, held inside limits, easing into them  |
| `BR_WAVE`   | oscillate (an alarm pulse, a swinging part)            |
| `BR_PATH`   | keyframes (glTF animations play as paths)              |

Channels are position, rotation, scale and tint. A new motion replacing
one under way glides in over `blend` seconds with position and speed kept
continuous, so a late or corrected PLC value never makes a part jump.
`br_wake` returns when a frame is next needed: the host sleeps until then.

```c
// A hoist reported moving at 1.2 m/s from x = 3.0 at time t, stopping at 9.
br_move(e, hoist, BR_POS, &(br_motion){.kind = BR_RATE, .start = t,
    .from = {3.0f, 0, 0, 0}, .rate = {1.2f, 0, 0, 0}, .limited = 1,
    .lo = {0, 0, 0, 0}, .hi = {9, 0, 0, 0}, .soft = 0.3f, .blend = 0.25f});
```

## Camera paths

A fly-through or a turntable is stated once too (since 1.1): keys, the
time each is reached, and whether to loop. Positions and targets follow
Catmull-Rom curves, field of view and ortho size change linearly, and
`br_wake` keeps the host drawing while the camera moves.
`br_view_set_camera` ends the path (a click to orbit, say).

```c
br_camera keys[3] = {{.position = {6, 2, 0}, .target = {0, 1, 0}},
                     {.position = {0, 3, 6}, .target = {0, 1, 0}},
                     {.position = {-6, 2, 0}, .target = {0, 1, 0}}};
float at[3] = {0, 4, 8};
br_view_camera_path(e, view, keys, at, 3, now, 1);   // looping
```

## The tree, and reading back

Nodes form a tree. `br_node_child` gives a node's first child (of
`(br_node){0}`, the first top-level node) and `br_node_next` its next
sibling; both give `{0}` at the end. A loaded glTF model is a subtree, so
this is how to find its parts, hide all but one, or label them.

```c
static void hide_all_but(br_engine *e, br_node n, br_node keep)
{
    for (br_node c = br_node_child(e, n); c.id; c = br_node_next(e, c)) {
        if (c.id != keep.id) br_node_set_flags(e, c, BR_HIDDEN);
        hide_all_but(e, c, keep);
    }
}
```

`br_mat_get` and `br_light_get` return a material's or light's
description, to change one field and set it again (a flickering fire is
`br_light_get`, a new intensity, `br_light_set`).

