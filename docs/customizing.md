# Customizing brayer

From the simple to the deep: parameters, material code, passes of your
own, and the host services brayer runs on.

## Materials

`br_matdesc` is the glTF metallic-roughness model: base color, metallic,
roughness, reflectance, emission, and textures for each, alpha modes
(`BR_OPAQUE`, `BR_MASK`, `BR_BLEND`), double-sided, unlit, and triplanar
mapping (textures laid by world position, no uvs needed: good for
generated geometry). Any zero takes the default. Materials can be changed
at any time with `br_mat_set`; nodes see the change at the next frame.

## Color grading

A view can grade its picture after tone mapping (since 1.1):
`grade_gain` (white balance, a multiplier per channel), `grade_saturation`
and `grade_contrast` (added to 1), and `vignette` (0 to 1). Grading
touches lit pixels only, so display colors (unlit materials, lines,
outlines) stay exact, and a view with none pays nothing for it.

```c
br_view v = br_view_make(e, &(br_viewdesc){.features = BR_SHADOWS | BR_SKY,
    .tonemap = BR_TONE_ACES, .grade_gain = {1.04f, 1, 0.94f},
    .grade_saturation = 0.08f, .grade_contrast = 0.06f, .vignette = 0.35f});
```

## Picture environments

`br_env_set` with `BR_ENV_IMAGE` takes an equirectangular HDR picture. It
lights the scene through a small prefiltered cube, and with `BR_SKY` it is
the background, drawn from the picture itself at its own resolution. The
picture stays on the GPU with mips: 8 bytes a texel and a third more (a
4096 by 2048 picture is 85 MiB). For a sharp sky, give it about as many
texels a radian as the screen has pixels a radian: `width / 2 pi` against
`height / (2 tan(fov / 2))`. 4096 wide gives 652; a 1080p view with a 60
degree field needs 935, a long lens more. The sky depends only on the
view's direction, at any distance from the origin.

## Material code

A shader made with `br_shader_make` adds your GLSL 4.50 to brayer's mesh
shaders. A surface function runs per pixel after the material is read and
before lighting; a vertex function runs per vertex after it is placed in
the world. Either may be empty. A material uses it through `shader`, and
passes it two vectors of its own, `params[0]` and `params[1]` (in the
code, `br_params[0]` and `br_params[1]`), so one shader serves many
materials.

The surface function gets the surface as brayer has read it and may
change any of it: `color`, `normal`, `metallic`, `roughness`,
`occlusion`, `emissive`, and `unlit` (true: `color` is the result, shown
as given, no lighting). Besides `br_time()` (seconds, the engine clock)
and `br_slot` (the node), it can see the light as brayer's lighting does:
`br_sun_dir()` (unit, toward the sun), `br_sun_light()` (its color times
intensity), `br_sun_shadow(world, normal)` (1 lit to 0 in shadow) and
`br_ambient(normal)` (the environment's diffuse light). The full list is
in the header at `br_shader_make`. Three examples, all in
`examples/shaders.c`:

![Toon shading, a pulsing alarm glow, flow along two pipes](gallery/shaders.jpg)

Toon shading: three flat tones from the sun and its shadows, ink at the
outline. It lights itself, so it says `unlit`:

```c
br_shader toon = br_shader_make(e, BR_S(
    "void br_surface(inout br_surf s)\n"
    "{\n"
    "    float l = max(dot(s.normal, br_sun_dir()), 0.0)\n"
    "            * br_sun_shadow(s.world, s.normal);\n"
    "    float tone = l > 0.45 ? 1.0 : l > 0.05 ? 0.72 : 0.48;\n"
    "    float edge = 1.0 - smoothstep(0.2, 0.3, dot(s.normal, s.view));\n"
    "    s.color.rgb = mix(s.color.rgb * tone, vec3(0.03), edge);\n"
    "    s.unlit = true;\n"
    "}\n"), BR_S(""));
br_mat red = br_mat_make(e, &(br_matdesc){.color = br_rgb(0xe0533d),
                                          .shader = toon});
```

An alarm: the surface glows, pulsing. `params[0]` is the glow's color
(rgb, brighter than 1 to bloom) and its pulses a second (w):

```c
br_shader pulse = br_shader_make(e, BR_S(
    "void br_surface(inout br_surf s)\n"
    "{\n"
    "    float k = 0.5 - 0.5 * cos(6.2831853 * br_params[0].w * br_time());\n"
    "    s.emissive += br_params[0].rgb * k * k;\n"
    "}\n"), BR_S(""));
br_mat tripped = br_mat_make(e, &(br_matdesc){.color = br_rgb(0x6a2a24),
    .shader = pulse, .params = {{1.6f, 0.1f, 0.05f, 2}}});
```

Flow in a pipe: stripes run along a cylinder (its `uv.y` runs along its
length) at a set speed, edges softened by a pixel so they never shimmer.
`params[0]`: stripes along the pipe (x) and stripes a second (y, its sign
the direction); `params[1]`: their color (rgb) and glow (w):

```c
br_shader flow = br_shader_make(e, BR_S(
    "void br_surface(inout br_surf s)\n"
    "{\n"
    "    float f = s.uv.y * br_params[0].x + br_time() * br_params[0].y;\n"
    "    float w = fwidth(f) + 1e-4;\n"
    "    float x = fract(f);\n"
    "    float on = smoothstep(0.0, w, x) - smoothstep(0.35, 0.35 + w, x);\n"
    "    s.color.rgb = mix(s.color.rgb, br_params[1].rgb, on);\n"
    "    s.emissive += br_params[1].rgb * br_params[1].w * on;\n"
    "}\n"), BR_S(""));
br_mat water = br_mat_make(e, &(br_matdesc){.color = br_rgb(0x8f979e),
    .metallic = 1, .roughness = 0.35f, .shader = flow,
    .params = {{9, 1.5f}, {0.1f, 0.45f, 1, 0.6f}}});
```

Brayer's lighting, shadows, fog and tone mapping apply to what the
surface function leaves (unless `unlit`). The code may `discard`.

Code that calls `br_time()` changes with the clock. Since 1.4 brayer sees
that in the source: while any material uses such a shader, every
`br_update` at a new time counts as a change and `br_wake` says now, so
the views keep drawing (each frame a full draw, as when anything moves).
Drop the material, or give it another shader, and idle frames are free
again. Before 1.4 such code froze unless something else moved.

A vertex function moves geometry on the GPU (waves, wind, conveyor belts)
at no CPU cost; picking does not see such movement. It gets `br_vert`
(world position, normal, uv, color) and the same `br_time()`,
`br_params` and `br_slot`.

## Passes of your own

`br_view_hook` calls a function at three points of a view's frame, with
the frame's framebuffer, depth texture, matrices and camera:

| Hook              | Target                        | Use                      |
|-------------------|-------------------------------|--------------------------|
| `BR_HOOK_OPAQUE`  | HDR or output, MSAA, depth    | your own opaque geometry |
| `BR_HOOK_BLEND`   | HDR or output, MSAA, depth    | after transparent things |
| `BR_HOOK_OVERLAY` | the sRGB output               | 2D overlays, markers     |

Draw with GL directly. Brayer rebinds its own state after a hook. If what
a hook draws changes from frame to frame, call `br_touch` so the view is
drawn again (brayer cannot see your state).

## Picking and labels

`br_pick` and `br_raycast` find the nearest triangle on the CPU (a BVH per
mesh, built on first use), with no GPU readback. `br_project` gives a
world point's pixel position for placing 2D labels (a host's text
renderer, such as one built on galley) over the 3D view.

## Host services

`br_host` is everything brayer needs from the outside:

- `glproc`: the OpenGL loader of the host's context (any 4.5 core
  context: SDL, GLFW, EGL, a toolkit's GL widget). Null runs everything
  but drawing (motion, picking, glTF), for tests and servers.
- `diag`: every diagnostic, as it happens.
- `shader`: sees every GLSL source brayer generates and may return a
  replacement (a translation, a hand-tuned version, a cache).
- `workers`: threads for the CPU passes of a frame (motion, culling,
  shadow lists); results are bit-identical with any number of them.

Memory comes from the arena given to `br_new`; `br_footprint` says how
much a descriptor needs. Pass a fixed block to bound memory exactly, or a
growable arena (`br_newarena` in the hosted layer).

## Embedding in a window

The hosted layer can open one itself (since 1.4): define `BRAYER_SDL`
where the implementation is compiled, link SDL3, and `br_start(title, w,
h)` makes a window, a GL context, the engine and a view; `while
(br_frame(e)) {}` shows it, sleeping while nothing moves, with the mouse
turning and zooming the camera; `br_end` frees it all. Without a title
`br_start` draws headless, and `br_snap` writes the picture to a PNG.

A program with its own window, loop or memory uses the core directly.
With SDL3, for example:

```c
static br_glfn load(void *ctx, char const *name)   // the loader, wrapped
{
    (void)ctx;
    return (br_glfn)SDL_GL_GetProcAddress(name);
}

SDL_GLContext gl = SDL_GL_CreateContext(window);   // 4.5 core requested
br_host h = {.glproc = load};
br_engine *e = br_new(&arena, 0, &h);
br_view v = br_view_make(e, &(br_viewdesc){.width = w, .height = h_px,
    .features = BR_SHADOWS, .to_framebuffer = 1, .framebuffer = 0});
for (;;) {
    br_update(e, seconds_now());
    if (br_draw(e, v)) SDL_GL_SwapWindow(window);
    wait_for_events_until(br_wake(e));
}
```

With `to_framebuffer`, brayer writes sRGB-encoded bytes into a plain
(non-sRGB) framebuffer.

Or keep the picture in the view's texture (`br_view_texture`, an sRGB
RGBA8 GL name) and draw it yourself in a context sharing brayer's.

Brayer draws in whichever GL context is current on the calling thread.
If the host keeps another context on that thread (a toolkit's window may
make its own current when it presents), make brayer's current again
before brayer's calls: with the hosted layer, `br_hostgl_current(e)`;
with your own loader, your toolkit's make-current call. Brayer checks
before it does any GL work: a call made while another context is current
(one not sharing brayer's objects) is reported once as `BR_D_GL`, naming
the call, and does nothing. It never draws into, or deletes objects of,
the other context. A frame where nothing changed is not checked and
stays free.

Switching contexts behind a toolkit's back has a second half: the
toolkit still believes its own context current, and its next present
draws into brayer's. SDL3 does this with its accelerated window surface
(`SDL_FRAMEBUFFER_ACCELERATION`): it skips its make-current call, its
present fails in brayer's context with `GL_INVALID_OPERATION`, and the
window is not updated. After brayer's calls, give the toolkit its context
back the way it can see, before it presents; with SDL,
`SDL_GL_MakeCurrent(window, NULL)` (SDL then makes its own current
again). Since 1.3.1 brayer guards its side: it clears errors it finds
left in its context and reports them once (`BR_D_GL`, "left in brayer's
context by other code"), and it resets the pixel-store state and pixel
buffer bindings its uploads and reads depend on, so the picture stays
right; the toolkit's present still fails until the host does its part.

## Showing the picture through the CPU

A host whose screen is not a GL context (a software compositor, a remote
view, a box in a UI toolkit) reads the picture back. `br_view_read` waits
for the GPU every time; since 1.2, `br_view_read_begin` and
`br_view_read_end` never wait:

```c
br_update(e, now);
if (br_draw(e, v)) br_view_read_begin(e, v);
if (br_view_read_end(e, v, rgba)) show(rgba);   // width*height*4, rows top first
```

Call `br_view_read_end` every time round, drawn or not. Pictures arrive
about a frame late, in order, each once, and the last one always arrives.
While two copies are in flight and unfinished, `br_draw` on that view
holds its change (returns 0, and `br_wake` still says now), so drawing
never runs more than two pictures ahead of the GPU. On an Intel UHD 620 a
turning cube at 1920x1080 goes from 67 pictures a second with
`br_view_read` to 110 (800x600: 189 to 375), with nothing drawn in vain.

