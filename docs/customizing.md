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
the world. Either may be empty.

```c
br_shader stripes = br_shader_make(e,
    BR_S("void br_surface(inout br_surf s) {\n"
         "  float y = s.world.y * br_params[0].x - br_time();\n"
         "  float k = step(0.5, fract(y));\n"
         "  s.color.rgb = mix(s.color.rgb, br_params[1].rgb, k);\n"
         "}"),
    BR_S(""));
br_matdesc d = br_mat_defaults();
d.shader = stripes;
d.params[0] = (br_v4){4, 0, 0, 0};              // stripes a metre
d.params[1] = br_rgb(0xffc857);                  // their color
br_mat flow = br_mat_make(e, &d);
```

What the code sees (`br_surf`, `br_vert`, `br_params`, `br_time()`,
`br_slot`) is listed in the header at `br_shader_make`. Brayer's
lighting, shadows, fog and tone mapping apply to what the surface function
leaves; set `s.unlit = true` to show `s.color` exactly as given. The code
may `discard`. A vertex function moves geometry on the GPU (waves, wind,
conveyor belts) at no CPU cost; picking does not see such movement.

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

Brayer does not open windows. With SDL3, for example:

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

