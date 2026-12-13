// demo.c: brayer in a browser (wasm32, WebGL 2): hello_cube and the test
// scenes of tests/render.c, drawn as the native tests draw them, for
// web/test.mjs to compare with tests/golden; also the module behind
// web/test.html, which shows each one in a canvas. Built natively (gcc),
// it is the same program on OpenGL 4.5, to measure against:
//   sh web/build.sh                          the wasm (avcc)
//   cc -O2 web/demo.c -lm -ldl -lpthread     native: demo [frames] prints
//                                            each scene's frame time
// Exports: demo_start(scene, width, height, to_canvas) makes the engine,
// the scene and its view; demo_frame(seconds) updates and draws (1 when a
// picture was drawn); demo_wake() is when the next frame is needed
// (seconds; huge when nothing moves); demo_shot() draws the scene's test
// picture and returns its RGBA, top row first; demo_bench(n) draws n
// frames, each forced (br_touch), and reads the last back.
#ifdef __wasm__
#  define BRAYER_WEB
#  define EXPORT(name) __attribute__((export_name(#name)))
#else
#  define _POSIX_C_SOURCE 200809L
#  define BRAYER_HOSTED
#  define EXPORT(name)
#  include <stdio.h>
#  include <stdlib.h>
#endif
#define BRAYER_IMPLEMENTATION
#include "../brayer.h"
#include "../tests/scenes.h"

enum { S_HELLO, S_SPHERES, S_FEATURES, S_REFINED, S_LINE, S_CAD, S_GAME, S_STUDIO, S_SHADERS, S_N,
       S_PARTS = S_N };   // (parts: for measuring draw calls; no golden)

#ifdef __wasm__
// memory: the engine's arena grows by memory.grow (never freed: one
// engine an instance)
extern unsigned char __heap_base;
static uintptr_t heap_top;
void *malloc(size_t n)
{
    if (!heap_top) heap_top = ((uintptr_t)&__heap_base + 15) & ~(uintptr_t)15;
    uintptr_t p = heap_top, end = (uintptr_t)__builtin_wasm_memory_size(0) * 65536u;
    n = (n + 15) & ~(size_t)15;
    if (p + n > end && __builtin_wasm_memory_grow(0, (p + n - end + 65535) / 65536) == (size_t)-1) return 0;
    heap_top = p + n;
    return (void *)p;
}
void free(void *p) { (void)p; }
void br_log(char const *s, int32_t n);   // the page's console
double br_clock(void);                     // the page's clock (performance.now, seconds)
static double clock_fn(void *ctx) { (void)ctx; return br_clock(); }
#else
static void br_log(char const *s, int32_t n) { fprintf(stderr, "%.*s\n", (int)n, s); }
static double clock_fn(void *ctx) { return br_hostclock(ctx); }
#endif

static void *grow(void *ctx, ptrdiff_t *size)
{
    (void)ctx;
    return malloc((size_t)*size);
}

static void diag(void *ctx, br_diag const *d)
{
    (void)ctx;
    br_log(d->msg.data, (int32_t)d->msg.len);
}

#ifdef __wasm__
static br_glproc glproc(void) { return br_webgl(); }
#else
static br_glproc glproc(void)
{
    static br_glproc p;
    if (!p) p = br_hostgl();
    return p;
}
#endif

static br_engine *e;
static br_view v;
static int scene, canvas;
static int32_t vw, vh;
static uint8_t *pixels;

static br_viewdesc vd;

static void view(br_viewdesc d, br_camera c)
{
    d.width = vw;
    d.height = vh;
    d.to_framebuffer = canvas;
    vd = d;
    v = br_view_make(e, &d);
    br_view_set_camera(e, v, &c, 0);
}

// the view's features (BR_SHADOWS, ...) and multisampling, changed
EXPORT(demo_features) void demo_features(uint32_t features, int32_t msaa)
{
    vd.features = features;
    vd.msaa = msaa;
    br_view_set(e, v, &vd);
}

// the canvas's new size in pixels
EXPORT(demo_resize) void demo_resize(int32_t w, int32_t h)
{
    vd.width = vw = w;
    vd.height = vh = h;
    br_view_set(e, v, &vd);
}

EXPORT(demo_start) int32_t demo_start(int32_t which, int32_t w, int32_t h, int32_t to_canvas)
{
    static br_arena arena;
    arena = (br_arena){.grow = grow};
    scene = which, vw = w, vh = h, canvas = to_canvas;
    pixels = (uint8_t *)malloc((size_t)w * (size_t)h * 4);
    e = br_new(&arena, &(br_desc){.max_nodes = 60000, .vertex_bytes = 24 << 20, .index_bytes = 16 << 20},
               &(br_host){.glproc = glproc(), .diag = diag});
    if (!e) return 0;
    br_clock_set(e, clock_fn, 0);
    switch (which) {
    case S_HELLO:   // examples/hello_cube.c
        scene_hello(e);
        view((br_viewdesc){.features = BR_RICH}, (br_camera){.position = {2.5f, 2, 3}, .target = {0, 0.5f, 0}});
        break;
    case S_SPHERES:
        scene_spheres(e, 0xc8402a);
        br_light_make(e, &(br_lightdesc){.kind = BR_SUN, .direction = {-0.4f, -0.6f, -0.7f}, .intensity = 3});
        view((br_viewdesc){.features = BR_SKY | BR_HDR}, (br_camera){.position = {0, 0, 7.5f}, .fov = 0.75f});
        break;
    case S_FEATURES: case S_REFINED: {
        br_mat grey = sc_mat(e, 0x8899aa, 0, 0.6f), red = sc_mat(e, 0xd04020, 0, 0.3f), gold = sc_mat(e, 0xe0c070, 1, 0.25f);
        br_node box = br_node_make(e, &(br_nodedesc){.mesh = br_box(e, (br_v3){1, 1, 1}), .mat = red, .position = {0, 0.5f, 0}, .user = 1});
        br_node_make(e, &(br_nodedesc){.mesh = br_sphere(e, 0.6f, 48), .mat = gold, .position = {1.6f, 0.6f, 0.3f}, .user = 2});
        br_node_make(e, &(br_nodedesc){.mesh = br_torus(e, 0.5f, 0.15f, 48), .mat = grey, .position = {-1.5f, 0.15f, 0.5f},
                                        .flags = BR_OUTLINE1, .user = 3});
        br_node_make(e, &(br_nodedesc){.mesh = br_plane(e, 20, 20), .mat = grey, .user = 4});
        br_light_make(e, &(br_lightdesc){.kind = BR_SUN, .direction = {0.3f, -0.7f, 0.9f}, .intensity = 3, .shadows = 1});
        br_light_make(e, &(br_lightdesc){.kind = BR_POINT, .position = {0, 1.5f, 1.5f}, .color = {1, 0.5f, 0.2f}, .intensity = 4});
        br_camera c = {.position = {3, 2.2f, 4.5f}, .target = {0, 0.4f, 0}};
        view((br_viewdesc){.features = BR_SHADOWS | BR_AO | BR_SKY | BR_OUTLINE | BR_BLOOM | BR_FOG, .fog_density = 0.02f}, c);
        br_move(e, box, BR_ROT, &(br_motion){.kind = BR_RATE, .rate = {0, 1.5707963f, 0}});
        if (which == S_REFINED) {   // the features picture, then still and refined, as in tests/render.c
            br_update(e, 0.5);
            br_draw(e, v);
            br_stop(e, box, BR_ROT);
            vd = (br_viewdesc){.width = w, .height = h, .features = BR_SHADOWS | BR_SKY | BR_REFINE, .refine_frames = 8,
                               .to_framebuffer = canvas};
            br_view_set(e, v, &vd);
        }
        break;
    }
    case S_LINE: {
        sc_line_t L = scene_line(e);
        scene_line_move(e, &L, 0, 0);
        view((br_viewdesc){.features = BR_SHADOWS | BR_GRID}, (br_camera){.position = {-14, 13, 18}, .target = {-4, 1, 0}, .fov = 0.8f});
        break;
    }
    case S_CAD: {
        br_node sel = {0};
        scene_cad(e, 3000, &sel);
        br_node_set_flags(e, sel, BR_OUTLINE2);
        view((br_viewdesc){.features = BR_SHADOWS | BR_AO | BR_OUTLINE | BR_SKY},
             br_frame_box((br_camera){.position = {9, 7, 12}, .target = {3, 2, 3}}, (br_v3){0, 0, 0}, (br_v3){8, 8, 8},
                          (float)w / (float)h));
        break;
    }
    case S_GAME:
        scene_game(e, 300, 64, 24);
        view((br_viewdesc){.features = BR_SHADOWS | BR_AO | BR_SKY | BR_BLOOM | BR_FOG, .fog_density = 0.015f, .exposure = 1.4f},
             (br_camera){.position = {0, 6, 22}, .target = {0, 0, 0}});
        break;
    case S_STUDIO:
        scene_studio(e);
        view((br_viewdesc){.msaa = 4, .features = BR_SHADOWS | BR_AO | BR_SKY | BR_PREPASS | BR_HDR | BR_BLOOM},
             (br_camera){.position = {1.5f, 2.6f, 5.5f}, .target = {0, 0.4f, 0}, .fov = 0.8f});
        break;
    case S_SHADERS:   // examples/shaders.c
        scene_shaders(e);
        view((br_viewdesc){.features = BR_SHADOWS | BR_AO | BR_SKY | BR_BLOOM},
             (br_camera){.position = {0.1f, 2.4f, 5.0f}, .target = {0, 0.45f, -0.2f}});
        break;
    case S_PARTS: {   // a CAD export as it often is: 2,000 parts, each a mesh of its own (no instancing)
        br_mat m[4] = {sc_mat(e, 0xb8bec6, 1, 0.3f), sc_mat(e, 0x2f6fb0, 0, 0.45f), sc_mat(e, 0xd94f30, 0, 0.4f),
                       sc_mat(e, 0x3c3f44, 0, 0.7f)};
        for (int i = 0; i < 2000; i++) {
            float x = (float)(i % 20) * 0.5f, y = (float)((i / 20) % 10) * 0.5f, z = (float)(i / 200) * 0.5f;
            br_mesh mesh = i % 2 ? br_cylinder(e, 0.1f + 0.0001f * (float)i, 0.3f, 8 + i % 7)
                                 : br_box(e, (br_v3){0.3f, 0.2f + 0.0001f * (float)i, 0.25f});
            br_node_make(e, &(br_nodedesc){.mesh = mesh, .mat = m[i % 4], .position = {x, y, z}});
        }
        br_light_make(e, &(br_lightdesc){.kind = BR_SUN, .direction = {-0.5f, -1, -0.3f}, .intensity = 2.5f, .shadows = 1});
        view((br_viewdesc){.features = BR_SHADOWS | BR_SKY},
             br_frame_box((br_camera){.position = {9, 7, 12}, .target = {3, 2, 3}}, (br_v3){0, 0, 0}, (br_v3){10, 5, 5},
                          (float)w / (float)h));
        break;
    }
    default:
        return 0;
    }
    return 1;
}

EXPORT(demo_frame) int32_t demo_frame(double t)
{
    br_update(e, t);
    return br_draw(e, v);
}

EXPORT(demo_wake) double demo_wake(void) { return br_wake(e); }

// every program the first picture needs begun; 1 when all are built
EXPORT(demo_warm) int32_t demo_warm(void) { return br_view_warm(e, v); }

// the context lost, and restored (1 when the engine draws again)
EXPORT(demo_lost) void demo_lost(void) { br_gpu_lost(e); }
EXPORT(demo_restore) int32_t demo_restore(void) { return br_gpu_restore(e); }

// a frame drawn without an update; whether the engine has a GPU
EXPORT(demo_draw) int32_t demo_draw(void) { return br_draw(e, v); }
EXPORT(demo_gpu) int32_t demo_gpu(void) { return e && e->gl; }

// the last frame's draw calls and commands
EXPORT(demo_calls) int32_t demo_calls(void) { return br_view_stats(e, v).calls; }
EXPORT(demo_commands) int32_t demo_commands(void) { return br_view_stats(e, v).commands; }
// the last frame's CPU time in br_draw's submission (uploads and GL calls), ms
EXPORT(demo_submit_ms) double demo_submit_ms(void) { return br_view_stats(e, v).cpu_submit_ms; }

// The test picture: at the moment tests/render.c takes it.
static double const shot_at[S_N + 1] = {2.0, 0, 0.5, 1, 1.7, 0, 2.0, 0, 0.3, 0};
EXPORT(demo_shot) uint8_t *demo_shot(void)
{
    if (scene == S_REFINED)
        for (int i = 0; i < 20; i++) demo_frame(shot_at[scene] + i * 0.016);
    else
        demo_frame(shot_at[scene]);
    br_view_read(e, v, pixels);
    return pixels;
}

EXPORT(demo_bench) int32_t demo_bench(int32_t n)
{
    static double t = 10;
    int32_t drawn = 0;
    for (int32_t i = 0; i < n; i++) {
        br_touch(e);
        drawn += demo_frame(t += 1.0 / 60);
    }
    br_view_read(e, v, pixels);
    return drawn;
}

#ifndef __wasm__
// native: each scene's picture (.work/web/native-NAME.png) and frame time
int main(int argc, char **argv)
{
    static char const *const name[S_N] = {"hello", "spheres", "features", "refined", "line", "cad", "game", "studio", "shaders"};
    int frames = argc > 1 ? atoi(argv[1]) : 30;
    if (!glproc()) { fprintf(stderr, "no OpenGL 4.5\n"); return 1; }
    printf("%s\n", br_hostgl_renderer());
    for (int s = 0; s < S_N; s++) {
        if (!demo_start(s, 512, 320, 0)) return 1;
        char path[64];
        snprintf(path, sizeof path, ".work/web/native-%s.png", name[s]);
        br_writepng(path, 512, 320, demo_shot());
        demo_bench(10);
        double ms = 1e30;   // the best of five runs, as web/demo.js measures
        for (int k = 0; k < 5; k++) {
            double t0 = br_hostclock(0);
            demo_bench(frames);
            double t = (br_hostclock(0) - t0) * 1e3 / frames;
            if (t < ms) ms = t;
        }
        printf("  %-9s %6.2f ms a frame (%d frames, 512x320)\n", name[s], ms, frames);
        br_free(e);
    }
    return 0;
}
#endif
