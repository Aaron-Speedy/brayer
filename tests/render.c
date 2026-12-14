// GPU tests, headless: pictures of the test scenes compared with golden
// images (tolerances allow for other GPUs and drivers), plus the
// properties that must hold exactly: idle frames draw nothing, display
// colors are shown as given, refinement converges and stops, identical
// input gives identical pixels, picking agrees with the picture, and PNG
// round trips. Goldens are written when missing (run with -update to
// rewrite them all). Exits nonzero on failure.
#define BRAYER_IMPLEMENTATION
#define BRAYER_HOSTED
#include "../brayer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/stat.h>
#include <dlfcn.h>
#include "scenes.h"

static int fails, checks, update;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static int ndiag;
static void diag(void *c, br_diag const *d) { (void)c; ndiag++; printf("  diag %d: %.*s\n", d->code, (int)d->msg.len, d->msg.data); }
static br_glproc glproc;

#define W 512
#define H 320

static br_engine *mk(br_arena *a)
{
    br_host h = {0};
    h.glproc = glproc;
    h.diag = diag;
    return br_new(a, &(br_desc){.max_nodes = 60000}, &h);
}

// Compares a picture with tests/golden/name.png: mean absolute difference
// per channel, and the share of pixels off by more than 24 in some channel.
static void golden(char const *name, uint8_t const *px, double mean_tol, double share_tol)
{
    char path[256], out[256];
    snprintf(path, sizeof path, "tests/golden/%s.png", name);
    snprintf(out, sizeof out, ".work/%s.png", name);
    br_writepng(out, W, H, px);
    br_arena a = br_newarena(1 << 20);
    br_str s = br_readfile(&a, path);
    br_texdata t;
    if (update || !s.data || !br_png_decode(&a, s, &t)) {
        br_writepng(path, W, H, px);
        printf("  golden %s written\n", name);
        br_freechain(&a);
        return;
    }
    CHECK(t.width == W && t.height == H, "%s: golden size", name);
    double sum = 0;
    long off = 0;
    static uint8_t diff[W * H * 4];
    for (int i = 0; i < W * H; i++) {
        int worst = 0;
        for (int k = 0; k < 3; k++) {
            int d = abs((int)px[i * 4 + k] - (int)t.rgba[i * 4 + k]);
            sum += d;
            if (d > worst) worst = d;
        }
        off += worst > 24;
        for (int k = 0; k < 3; k++) diff[i * 4 + k] = (uint8_t)(worst * 4 > 255 ? 255 : worst * 4);
        diff[i * 4 + 3] = 255;
    }
    double mean = sum / (W * H * 3), share = (double)off / (W * H);
    snprintf(out, sizeof out, ".work/%s.diff.png", name);
    br_writepng(out, W, H, diff);
    printf("  %-14s mean %.3f, off %.4f%%\n", name, mean, share * 100);
    CHECK(mean <= mean_tol && share <= share_tol, "%s: differs from golden (mean %.3f > %.3f or share %.4f > %.4f)", name, mean, mean_tol, share, share_tol);
    br_freechain(&a);
}

static void shoot(br_engine *e, br_view v, double t, uint8_t *px)
{
    br_update(e, t);
    br_draw(e, v);
    br_view_read(e, v, px);
}

static uint8_t px[W * H * 4], px2[W * H * 4], pv[W * H * 4];

static void test_spheres(void)
{
    br_arena a = br_newarena(1 << 24);
    br_engine *e = mk(&a);
    scene_spheres(e, 0xc8402a);
    br_light_make(e, &(br_lightdesc){.kind = BR_SUN, .direction = {-0.4f, -0.6f, -0.7f}, .intensity = 3});
    br_view v = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = BR_SKY | BR_HDR});
    br_view_set_camera(e, v, &(br_camera){.position = {0, 0, 7.5f}, .fov = 0.75f}, 0);
    shoot(e, v, 0, px);
    golden("spheres", px, 1.5, 0.005);
    // idle: nothing changed, nothing drawn
    br_update(e, 1);
    CHECK(br_draw(e, v) == 0, "idle frame drew");
    CHECK(br_wake(e) > 1e300, "idle engine wakes never");
    br_freechain(&a);
}

// examples/hello_cube.c's picture (the web test's first, web/test.mjs)
static void test_hello(void)
{
    br_arena a = br_newarena(1 << 24);
    br_engine *e = mk(&a);
    scene_hello(e);
    br_view v = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = BR_RICH});
    br_view_set_camera(e, v, &(br_camera){.position = {2.5f, 2, 3}, .target = {0, 0.5f, 0}}, 0);
    shoot(e, v, 2.0, px);
    golden("hello", px, 1.5, 0.005);
    br_freechain(&a);
}

// examples/shaders.c's picture: material code (web/demo.c draws it too)
static void test_shaders(void)
{
    br_arena a = br_newarena(1 << 24);
    br_engine *e = mk(&a);
    scene_shaders(e);
    br_view v = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = BR_SHADOWS | BR_AO | BR_SKY | BR_BLOOM});
    br_view_set_camera(e, v, &(br_camera){.position = {0.1f, 2.4f, 5.0f}, .target = {0, 0.45f, -0.2f}}, 0);
    shoot(e, v, 0.3, px);
    golden("shaders", px, 1.5, 0.01);
    br_freechain(&a);
}

// what the other pictures leave out (web/demo.c draws it in browsers too)
static void test_studio(void)
{
    br_arena a = br_newarena(1 << 24);
    br_engine *e = mk(&a);
    scene_studio(e);
    br_view v = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .msaa = 4,
        .features = BR_SHADOWS | BR_AO | BR_SKY | BR_PREPASS | BR_HDR | BR_BLOOM});
    br_view_set_camera(e, v, &(br_camera){.position = {1.5f, 2.6f, 5.5f}, .target = {0, 0.4f, 0}, .fov = 0.8f}, 0);
    shoot(e, v, 0, px);
    golden("studio", px, 1.5, 0.01);
    br_freechain(&a);
}

static void test_features(void)
{
    br_arena a = br_newarena(1 << 24);
    br_engine *e = mk(&a);
    br_mat grey = sc_mat(e, 0x8899aa, 0, 0.6f), red = sc_mat(e, 0xd04020, 0, 0.3f), gold = sc_mat(e, 0xe0c070, 1, 0.25f);
    br_node box = br_node_make(e, &(br_nodedesc){.mesh = br_box(e, (br_v3){1, 1, 1}), .mat = red, .position = {0, 0.5f, 0}, .user = 1});
    br_node_make(e, &(br_nodedesc){.mesh = br_sphere(e, 0.6f, 48), .mat = gold, .position = {1.6f, 0.6f, 0.3f}, .user = 2});
    br_node_make(e, &(br_nodedesc){.mesh = br_torus(e, 0.5f, 0.15f, 48), .mat = grey, .position = {-1.5f, 0.15f, 0.5f}, .flags = BR_OUTLINE1, .user = 3});
    br_node_make(e, &(br_nodedesc){.mesh = br_plane(e, 20, 20), .mat = grey, .user = 4});
    br_light_make(e, &(br_lightdesc){.kind = BR_SUN, .direction = {0.3f, -0.7f, 0.9f}, .intensity = 3, .shadows = 1});
    br_light_make(e, &(br_lightdesc){.kind = BR_POINT, .position = {0, 1.5f, 1.5f}, .color = {1, 0.5f, 0.2f}, .intensity = 4});
    br_view v = br_view_make(e, &(br_viewdesc){.width = W, .height = H,
        .features = BR_SHADOWS | BR_AO | BR_SKY | BR_OUTLINE | BR_BLOOM | BR_FOG, .fog_density = 0.02f});
    br_view_set_camera(e, v, &(br_camera){.position = {3, 2.2f, 4.5f}, .target = {0, 0.4f, 0}}, 0);
    br_move(e, box, BR_ROT, &(br_motion){.kind = BR_RATE, .rate = {0, 1.5707963f, 0}});
    shoot(e, v, 0.5, px);
    golden("features", px, 1.5, 0.01);
    // same input, same pixels
    br_view v2 = br_view_make(e, &(br_viewdesc){.width = W, .height = H,
        .features = BR_SHADOWS | BR_AO | BR_SKY | BR_OUTLINE | BR_BLOOM | BR_FOG, .fog_density = 0.02f});
    br_view_set_camera(e, v2, &(br_camera){.position = {3, 2.2f, 4.5f}, .target = {0, 0.4f, 0}}, 0);
    br_draw(e, v2);
    br_view_read(e, v2, px2);
    CHECK(!memcmp(px, px2, sizeof px), "two views of the same scene differ");
    // picking matches what the picture shows: the box at its projected centre
    br_v3 p = br_project(e, v, (br_v3){0, 0.5f, 0});
    br_hit h;
    CHECK(br_pick(e, v, p.x, p.y, &h) && h.user == 1, "pick at the box's projection: user %u", h.user);
    // refinement: when still, frames are drawn until refine_frames, then none
    br_stop(e, box, BR_ROT);
    br_viewdesc rd = {.width = W, .height = H, .features = BR_SHADOWS | BR_SKY | BR_REFINE, .refine_frames = 8};
    br_view_set(e, v, &rd);
    int drawn = 0;
    for (int i = 0; i < 20; i++) {
        br_update(e, 1 + i * 0.016);
        drawn += br_draw(e, v);
    }
    CHECK(drawn == 9, "refinement draws 1 + 8 frames then stops: %d", drawn);
    CHECK(br_wake(e) > 1e300, "refined view: wake never");
    br_view_read(e, v, px);
    golden("refined", px, 1.5, 0.01);
    br_freechain(&a);
}

// A lean HMI view: unlit colors and the background exactly as given,
// in both the direct path and the HDR path.
static void test_display_colors(void)
{
    br_arena a = br_newarena(1 << 24);
    br_engine *e = mk(&a);
    br_matdesc d = br_mat_defaults();
    d.flags = BR_MAT_UNLIT;
    uint32_t cols[4] = {0xffc857, 0x2f6fb0, 0xffffff, 0x101820};
    for (int i = 0; i < 4; i++) {
        d.color = br_rgb(cols[i]);
        br_node_make(e, &(br_nodedesc){.mesh = br_plane(e, 1, 1), .mat = br_mat_make(e, &d), .position = {(float)i * 1.2f - 1.8f, 0, 0},
                                        .rotation = br_axis_angle((br_v3){1, 0, 0}, 1.5707963f)});
    }
    for (int path = 0; path < 2; path++) {
        br_view v = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = path ? BR_HDR | BR_BLOOM : 0,
                                                  .background = br_rgb(0x203040)});
        br_view_set_camera(e, v, &(br_camera){.position = {0, 0, 5}, .ortho = 3}, 0);
        shoot(e, v, 0, px);
        int worst = 0;
        for (int i = 0; i < 4; i++) {
            br_v3 s = br_project(e, v, (br_v3){(float)i * 1.2f - 1.8f, 0, 0});
            uint8_t const *q = px + ((int)s.y * W + (int)s.x) * 4;
            for (int k = 0; k < 3; k++) {
                int want = (int)((cols[i] >> (16 - 8 * k)) & 255);
                if (abs(q[k] - want) > worst) worst = abs(q[k] - want);
            }
        }
        uint8_t const *b = px + 4 * (5 * W + 5);
        int bw = abs(b[0] - 0x20) + abs(b[1] - 0x30) + abs(b[2] - 0x40);
        CHECK(worst <= 1 && bw <= 2, "%s path: display colors off by %d, background by %d", path ? "HDR" : "direct", worst, bw);
    }
    br_freechain(&a);
}

// The extension points: a material shader (surface code reading the
// material's params) and hooks (called once per drawn frame, with GL in
// hand; brayer's state survives what they bind).
static int hook_calls;
static void (*gl_bindbufferbase)(unsigned, unsigned, unsigned);
static void the_hook(void *ctx, br_engine *e, br_view v, br_passinfo const *pi)
{
    (void)ctx; (void)e; (void)v;
    hook_calls++;
    if (pi->hook == BR_HOOK_BLEND) {
        // rude: unbind brayer's uniform block and storage buffers
        gl_bindbufferbase(0x8A11, 0, 0);
        for (unsigned k = 1; k < 8; k++) gl_bindbufferbase(0x90D2, k, 0);
    }
}

static void test_extensions(void)
{
    br_arena a = br_newarena(1 << 24);
    br_engine *e = mk(&a);
    gl_bindbufferbase = (void (*)(unsigned, unsigned, unsigned))glproc(0, "glBindBufferBase");
    br_shader sh = br_shader_make(e, BR_S("void br_surface(inout br_surf s) { s.unlit = true; s.color = br_params[0]; }"),
                                  BR_S("void br_vertex(inout br_vert v) { v.world.y += br_params[1].x; }"));
    br_matdesc d = br_mat_defaults();
    d.shader = sh;
    d.params[0] = br_rgb(0x3399cc);
    d.params[1] = (br_v4){1.0f, 0, 0, 0};   // lifted 1 m by the vertex code
    br_node_make(e, &(br_nodedesc){.mesh = br_plane(e, 1, 1), .mat = br_mat_make(e, &d),
                                    .rotation = br_axis_angle((br_v3){1, 0, 0}, 1.5707963f)});
    br_view v = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = BR_HDR | BR_BLOOM});
    br_view_set_camera(e, v, &(br_camera){.position = {0, 0, 5}, .ortho = 4}, 0);
    for (int k = 0; k < BR_NHOOKS; k++) br_view_hook(e, v, k, the_hook, 0);
    shoot(e, v, 0, px);
    br_v3 sp = br_project(e, v, (br_v3){0, 1, 0});
    uint8_t const *q = px + ((int)sp.y * W + (int)sp.x) * 4;
    CHECK(abs(q[0] - 0x33) <= 1 && abs(q[1] - 0x99) <= 1 && abs(q[2] - 0xcc) <= 1, "custom shader color %02x%02x%02x at its lifted place", q[0], q[1], q[2]);
    CHECK(hook_calls == 3, "hooks called %d times for one frame", hook_calls);
    shoot(e, v, 0, px);
    CHECK(hook_calls == 3, "no frame, no hooks");
    br_freechain(&a);
}

// A spot light's shadow: a box under a spot casts one onto the floor.
static void test_spot_shadow(void)
{
    br_arena a = br_newarena(1 << 24);
    br_engine *e = mk(&a);
    br_env_set(e, &(br_envdesc){.kind = BR_ENV_COLOR, .zenith = {0.02f, 0.02f, 0.02f}});
    br_mat grey = sc_mat(e, 0xb0b0b0, 0, 0.8f);
    br_node_make(e, &(br_nodedesc){.mesh = br_plane(e, 12, 12), .mat = grey});
    br_node_make(e, &(br_nodedesc){.mesh = br_box(e, (br_v3){1, 1, 1}), .mat = grey, .position = {0, 1.0f, 0}});
    br_light l = br_light_make(e, &(br_lightdesc){.kind = BR_SPOT, .position = {0, 4, 0}, .direction = {0, -1, 0}, .intensity = 40,
                                                   .range = 10, .outer = 0.7f, .inner = 0.5f, .shadows = 1});
    br_view v = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = BR_SHADOWS});
    br_view_set_camera(e, v, &(br_camera){.position = {0, 9, 0.01f}, .target = {0, 0, 0}, .fov = 0.9f}, 0);
    shoot(e, v, 0, px);
    br_v3 c = br_project(e, v, (br_v3){0, 0, 0.62f}), lit = br_project(e, v, (br_v3){1.6f, 0, 0});
    // under the box, by the side of its top face: shadowed floor
    uint8_t const *q = px + ((int)c.y * W + (int)c.x) * 4, *r = px + ((int)lit.y * W + (int)lit.x) * 4;
    br_lightdesc d = {.kind = BR_SPOT, .position = {0, 4, 0}, .direction = {0, -1, 0}, .intensity = 40, .range = 10, .outer = 0.7f, .inner = 0.5f};
    (void)q;
    br_v3 sh = br_project(e, v, (br_v3){0.75f, 0, 0});
    uint8_t const *s1 = px + ((int)sh.y * W + (int)sh.x) * 4;
    int shadowed = s1[0];
    br_light_set(e, l, &d);   // the same light without its shadow
    shoot(e, v, 0, px2);
    int unshadowed = px2[((int)sh.y * W + (int)sh.x) * 4];
    printf("  spot shadow: floor beside the box %d, in its shadow %d, the same spot unshadowed %d\n", r[0], shadowed, unshadowed);
    CHECK(shadowed + 40 < unshadowed && r[0] > 60, "spot shadow missing (%d vs %d)", shadowed, unshadowed);
    // a point light: the same box shadows the floor in every direction
    br_lightdesc pd = {.kind = BR_POINT, .position = {0, 2.2f, 0}, .intensity = 25, .range = 10, .shadows = 1};
    br_light_set(e, l, &pd);
    shoot(e, v, 0, px);
    int ps[4], pu[4];
    br_v3 pts[4] = {{0.9f, 0, 0}, {-0.9f, 0, 0}, {0, 0, 0.9f}, {0, 0, -0.9f}};
    for (int k = 0; k < 4; k++) { br_v3 q2 = br_project(e, v, pts[k]); ps[k] = px[((int)q2.y * W + (int)q2.x) * 4]; }
    pd.shadows = 0;
    br_light_set(e, l, &pd);
    shoot(e, v, 0, px2);
    int okp = 1;
    for (int k = 0; k < 4; k++) { br_v3 q2 = br_project(e, v, pts[k]); pu[k] = px2[((int)q2.y * W + (int)q2.x) * 4]; okp &= ps[k] + 40 < pu[k]; }
    printf("  point shadow: shadowed %d %d %d %d, unshadowed %d %d %d %d\n", ps[0], ps[1], ps[2], ps[3], pu[0], pu[1], pu[2], pu[3]);
    CHECK(okp, "point light shadow missing on some side");
    br_freechain(&a);
}

// An environment picture (equirectangular, linear): copied when set, so
// the caller may reuse its memory at once; it is the background and it
// lights the scene.
static void test_env_image(void)
{
    br_arena a = br_newarena(1 << 24);
    br_engine *e = mk(&a);
    static float img[64 * 32 * 3];
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 64; x++) {
            float *p = img + (y * 64 + x) * 3;
            p[0] = y < 16 ? 0.1f : 0.6f;   // top (sky) blue, bottom (ground) brown
            p[1] = y < 16 ? 0.3f : 0.4f;
            p[2] = y < 16 ? 0.9f : 0.2f;
        }
    br_env_set(e, &(br_envdesc){.kind = BR_ENV_IMAGE, .pixels = img, .width = 64, .height = 32});
    for (int k = 0; k < 64 * 32 * 3; k++) img[k] = 100;   // the caller reuses its memory
    br_node_make(e, &(br_nodedesc){.mesh = br_sphere(e, 1, 48), .mat = sc_mat(e, 0xffffff, 0, 0.9f)});
    br_view v = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = BR_SKY | BR_HDR, .tonemap = BR_TONE_LINEAR});
    br_view_set_camera(e, v, &(br_camera){.position = {0, 0, 4}}, 0);
    shoot(e, v, 0, px);
    uint8_t const *sky = px + (10 * W + 10) * 4, *gnd = px + ((H - 10) * W + 10) * 4;
    br_v3 top = br_project(e, v, (br_v3){0, 0.9f, 0.3f}), bot = br_project(e, v, (br_v3){0, -0.9f, 0.3f});
    uint8_t const *st = px + ((int)top.y * W + (int)top.x) * 4, *sb = px + ((int)bot.y * W + (int)bot.x) * 4;
    printf("  image environment: sky %d %d %d, ground %d %d %d; sphere top %d %d %d, bottom %d %d %d\n", sky[0], sky[1], sky[2],
           gnd[0], gnd[1], gnd[2], st[0], st[1], st[2], sb[0], sb[1], sb[2]);
    CHECK(sky[2] > sky[0] + 60 && gnd[0] > gnd[2] + 60, "the picture is the background");
    CHECK(st[2] > st[0] && sb[0] > sb[2], "the picture lights the sphere (blue from above, brown from below)");
    // the background is the picture at its own resolution (1.1): bands 2
    // texels tall in a 1024x512 picture are 0.7 degrees, 3.4 pixels here,
    // which the 128-texel lighting cube (a texel a band) blurs to grey
    static float bands[1024 * 512 * 3];
    for (int y = 0; y < 512; y++)
        for (int x = 0; x < 1024; x++)
            for (int c = 0; c < 3; c++) bands[(y * 1024 + x) * 3 + c] = (y / 2) % 2 ? 0.9f : 0.1f;
    br_env_set(e, &(br_envdesc){.kind = BR_ENV_IMAGE, .pixels = bands, .width = 1024, .height = 512});
    br_view_set_camera(e, v, &(br_camera){.position = {0, 0, 40}, .target = {0, 0, 50}, .fov = 1.0471976f}, 0);   // away from the sphere
    shoot(e, v, 0, px);
    float f = (H / 2) / tanf(0.5235988f);
    int good = 0, n = 0;
    for (int y = 4; y < H / 2 - 40; y++) {   // above the sphere: the sky, the column through the middle
        float el = atanf(((float)H / 2 - (float)y - 0.5f) / f), t = (1.5707963f - el) / 3.14159265f * 512;
        float edge = fabsf(t / 2 - floorf(t / 2 + 0.5f)) * 2;   // texels to the nearest band edge
        if (edge < 0.5f) continue;
        int want = ((int)(t / 2)) % 2 ? 243 : 89, got = px[(y * W + W / 2) * 4 + 1];
        good += abs(got - want) < 40;
        n++;
    }
    printf("  picture background: %d of %d pixels in the right band\n", good, n);
    CHECK(n > 50 && good >= n * 9 / 10, "the background is sharp: %d of %d pixels in the right band", good, n);
    // the sky is at infinity: it depends on the view's direction, never on
    // where the eye is (it broke into facets far from the origin)
    memcpy(px2, px, sizeof px);
    float dist[3] = {1e3f, 1e5f, 1e6f};
    int worst = 0;
    for (int k = 0; k < 3; k++) {
        br_view_set_camera(e, v, &(br_camera){.position = {0, 0, dist[k]}, .target = {0, 0, dist[k] + 10}, .fov = 1.0471976f}, 0);
        shoot(e, v, 0, px);
        for (int i = 0; i < W * H * 4; i++) {
            int d = abs((int)px[i] - (int)px2[i]);
            if (d > worst) worst = d;
        }
    }
    CHECK(worst <= 2, "the sky is the same from 1 km to 1000 km out: worst difference %d of 255", worst);
    br_freechain(&a);
}

// Reading back without waiting (1.2): the same bytes as br_view_read, each
// picture once and in order, a copy begun before a resize dropped, and
// neither call ever waiting for the GPU, checked by driving each case.
//
// The GPU held back, for the async read test: while held, every fence
// reads as not yet passed, whatever the GPU has done. Brayer only asks
// fences (ClientWaitSync with no timeout), so this decides what it sees,
// and the test drives each case instead of racing the GPU. Released, the
// GPU is settled with glFinish, so every fence has passed.
static int gpu_held, fence_waits, maps_held;
static unsigned (BR__APIENTRY *real_cws)(void *, unsigned, uint64_t);
static void *(BR__APIENTRY *real_map)(unsigned, ptrdiff_t, ptrdiff_t, unsigned);
static unsigned BR__APIENTRY held_cws(void *s, unsigned flags, uint64_t timeout)
{
    if (timeout) fence_waits++;
    return gpu_held ? 0x911B /* GL_TIMEOUT_EXPIRED */ : real_cws(s, flags, timeout);
}
static void *BR__APIENTRY held_map(unsigned b, ptrdiff_t o, ptrdiff_t n, unsigned acc)
{
    if (gpu_held) maps_held++;
    return real_map(b, o, n, acc);
}
static void gpu_settle(br_engine *e) { gpu_held = 0; if (!BR__ES) e->gl->f.Finish(); }   // (GLES3 reads wait anyway)

static void test_async_read(void)
{
    br_arena a = br_newarena(1 << 24);
    br_engine *e = mk(&a);
    scene_spheres(e, 0x2f6fb0);
    br_light_make(e, &(br_lightdesc){.kind = BR_SUN, .direction = {-0.4f, -0.6f, -0.7f}, .intensity = 3});
    static uint8_t ref[6][W * H * 4], got[W * H * 4];
    br_view v = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = BR_SHADOWS | BR_SKY});
    CHECK(!br_view_read_begin(e, v) && !br_view_read_end(e, v, got), "nothing to read before a draw");
    real_cws = e->gl->f.ClientWaitSync, real_map = e->gl->f.MapNamedBufferRange;
    e->gl->f.ClientWaitSync = held_cws, e->gl->f.MapNamedBufferRange = held_map;
    // picture k: camera k, drawn once; ref[k] read at once (br_view_read
    // waits for the GPU but leaves the copies in flight alone)
    double t = 0;
    #define AR_DRAW(k) (br_view_set_camera(e, v, &(br_camera){.position = {7 * sinf((k) * 0.4f), 2, 7 * cosf((k) * 0.4f)}}, 0), \
                        br_update(e, t += 0.1), br_draw(e, v) && br_view_read(e, v, ref[k]))
    #define AR_IS(k) (!memcmp(got, ref[k], sizeof got))
    if (!BR__ES) {
        // each picture asked for arrives once, the right one, once its copy
        // has finished, and asking before then is a no (never a wait)
        gpu_held = 1;
        b32 ok = AR_DRAW(0) && br_view_read_begin(e, v);
        b32 early = br_view_read_end(e, v, got);
        gpu_settle(e);
        CHECK(ok && !early && br_view_read_end(e, v, got) && AR_IS(0) && !br_view_read_end(e, v, got),
              "one picture: not there while the GPU works, then the right one, once");
        // two in flight, neither done: br_draw waits its turn, keeps the
        // change and says now; on release the newer arrives, the older is
        // dropped (never older after newer), then the held change is drawn
        gpu_held = 1;
        ok = AR_DRAW(1) && br_view_read_begin(e, v) && AR_DRAW(2) && br_view_read_begin(e, v);
        br_view_set_camera(e, v, &(br_camera){.position = {7 * sinf(3 * 0.4f), 2, 7 * cosf(3 * 0.4f)}}, 0);
        br_update(e, t += 0.1);
        int32_t waited = !br_draw(e, v) && br_wake(e) <= t;
        early = br_view_read_end(e, v, got);
        gpu_settle(e);
        CHECK(ok && waited && !early, "two copies in flight: br_draw waits its turn, and nothing is read");
        CHECK(br_view_read_end(e, v, got) && AR_IS(2) && !br_view_read_end(e, v, got), "released: the newer picture, once");
        CHECK(br_draw(e, v) && br_view_read(e, v, ref[3]) && br_view_read_begin(e, v), "the held change is drawn then");
        gpu_settle(e);
        CHECK(br_view_read_end(e, v, got) && AR_IS(3), "and arrives");
        // a begin while both copies are in flight (finished, not read out)
        // runs when one is read out: the last picture always arrives
        ok = AR_DRAW(4) && br_view_read_begin(e, v) && AR_DRAW(5) && br_view_read_begin(e, v);
        gpu_settle(e);
        ok = ok && AR_DRAW(0) && br_view_read_begin(e, v);   // both slots taken: queued
        b32 first = br_view_read_end(e, v, got) && AR_IS(5);
        gpu_settle(e);
        CHECK(ok && first && br_view_read_end(e, v, got) && AR_IS(0) && !br_view_read_end(e, v, got),
              "a begin with both copies taken: in order, the last picture last");
        CHECK(fence_waits == 0 && maps_held == 0, "fences only asked, never waited on (%d), no unfinished buffer mapped (%d)",
              fence_waits, maps_held);
    } else {
        // GLES3: a read is begun and ended in the same call, waiting
        b32 ok = 1;
        for (int k = 0; k < 3; k++)
            ok = ok && AR_DRAW(k) && br_view_read_begin(e, v) && br_view_read_end(e, v, got) && AR_IS(k) && !br_view_read_end(e, v, got);
        CHECK(ok, "each picture, once");
    }
    CHECK(memcmp(ref[0], ref[1], sizeof got) && memcmp(ref[1], ref[2], sizeof got), "the pictures differ");
    #undef AR_DRAW
    #undef AR_IS
    // a copy begun at another size is dropped, never written past rgba
    br_view_read_begin(e, v);
    br_view_set(e, v, &(br_viewdesc){.width = W / 2, .height = H / 2, .features = BR_SHADOWS | BR_SKY});
    gpu_settle(e);
    memset(got, 7, sizeof got);
    CHECK(!br_view_read_end(e, v, got) && got[0] == 7, "a copy begun before a resize is dropped");
    br_view_set(e, v, &(br_viewdesc){.width = W, .height = H, .features = BR_SHADOWS | BR_SKY});
    e->gl->f.ClientWaitSync = real_cws, e->gl->f.MapNamedBufferRange = real_map;
    // measured, not checked (it depends on the scheduler): the documented
    // loop as fast as it goes for half a second, a moving camera
    double worst_begin = 0, worst_miss = 0, t_start = br_hostclock(0);
    int shown = 0, drawn = 0, i = 0;
    while (br_hostclock(0) - t_start < 0.5) {
        br_view_set_camera(e, v, &(br_camera){.position = {7 * sinf(i * 0.05f), 2, 7 * cosf(i * 0.05f)}}, 0);
        br_update(e, 10 + i++);
        if (br_draw(e, v)) {
            drawn++;
            double t1 = br_hostclock(0);
            br_view_read_begin(e, v);
            double t2 = br_hostclock(0);
            if (t2 - t1 > worst_begin) worst_begin = t2 - t1;
        }
        double t2 = br_hostclock(0);
        int ok = br_view_read_end(e, v, got);
        double t3 = br_hostclock(0);
        if (!ok && t3 - t2 > worst_miss) worst_miss = t3 - t2;
        shown += ok;
    }
    printf("  async read: %d drawn, %d shown in 0.5 s, begin at worst %.3f ms, a miss at worst %.3f ms\n",
           drawn, shown, worst_begin * 1e3, worst_miss * 1e3);
    // measured too: a heavy frame's copy asked for at once
    static uint8_t big[1024 * 1024 * 4];
    br_view hv = br_view_make(e, &(br_viewdesc){.width = 1024, .height = 1024, .msaa = 4, .features = BR_SHADOWS | BR_SKY | BR_AO});
    br_view_set_camera(e, hv, &(br_camera){.position = {0, 2, 7.5f}}, 0);
    br_draw(e, hv);
    br_view_read(e, hv, big);   // the GPU idle
    br_view_set_camera(e, hv, &(br_camera){.position = {1, 2, 7.5f}}, 0);
    br_update(e, 200);
    br_draw(e, hv);
    br_view_read_begin(e, hv);
    double q0 = br_hostclock(0);
    int early = br_view_read_end(e, hv, big);
    double q1 = br_hostclock(0);
    printf("  async read: a 1024x1024 frame asked for at once: %s in %.3f ms\n", early ? "there" : "not there yet", (q1 - q0) * 1e3);
    gpu_settle(e);
    CHECK(early || br_view_read_end(e, hv, big), "a heavy frame's copy arrives");
    br_view_drop(e, hv);
    br_freechain(&a);
}

// Another GL context made current on the thread (a toolkit's window, 1.3):
// brayer notices, says so once, does nothing in it, and works again once
// its own context is current.
static void *egl_fn(void *lib, char const *name, size_t size, void *out)   // dlsym into a function pointer
{
    void *p = dlsym(lib, name);
    memcpy(out, &p, size);
    return p;
}

static void test_foreign_context(void)
{
    void *lib = dlopen("libEGL.so.1", RTLD_NOW | RTLD_LOCAL);
    void *(*cur_dpy)(void) = 0;
    void *(*mkctx)(void *, void *, void *, int32_t const *) = 0;
    unsigned (*makecur)(void *, void *, void *, void *) = 0;
    unsigned (*destroy)(void *, void *) = 0;
    if (!lib || !egl_fn(lib, "eglGetCurrentDisplay", sizeof cur_dpy, &cur_dpy) || !egl_fn(lib, "eglCreateContext", sizeof mkctx, &mkctx) ||
        !egl_fn(lib, "eglMakeCurrent", sizeof makecur, &makecur) || !egl_fn(lib, "eglDestroyContext", sizeof destroy, &destroy)) {
        printf("  foreign context: no EGL here; skipped\n");
        return;
    }
    br_arena a = br_newarena(1 << 24);
    br_engine *e = mk(&a);
    scene_spheres(e, 0x2f6fb0);
    br_light_make(e, &(br_lightdesc){.kind = BR_SUN, .direction = {-0.4f, -0.6f, -0.7f}, .intensity = 3});
    br_view v = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = BR_SHADOWS});
    br_camera cam = {.position = {0, 2, 7.5f}};
    br_view_set_camera(e, v, &cam, 0);
    shoot(e, v, 0.5, px2);
    // a second context, not sharing, full of buffers whose names are
    // brayer's own names too
    void *dpy = cur_dpy();
    int32_t attr[] = {0x3098, 4, 0x30FB, 5, 0x30FD, 1, 0x3038};
    void *other = mkctx(dpy, 0, 0, attr);
    CHECK(other && makecur(dpy, 0, 0, other), "a second context");
    void (*mkbufs)(int, unsigned *) = (void (*)(int, unsigned *))glproc(0, "glCreateBuffers");
    void (*storage)(unsigned, ptrdiff_t, void const *, unsigned) = (void (*)(unsigned, ptrdiff_t, void const *, unsigned))glproc(0, "glNamedBufferStorage");
    unsigned bufs[64];
    mkbufs(64, bufs);
    for (int i = 0; i < 64; i++) storage(bufs[i], 64, 0, 0);
    int before = ndiag;
    br_view_set_camera(e, v, &(br_camera){.position = {1, 2, 7.5f}}, 0);
    br_update(e, 1);
    int drew = br_draw(e, v), drew2 = br_draw(e, v);
    CHECK(!drew && !drew2 && ndiag == before + 1, "another context current: nothing drawn, said once (%d)", ndiag - before);
    ndiag = before;
    // brayer's own again: it draws, the same picture as before
    CHECK(br_hostgl_current(e), "br_hostgl_current");
    br_view_set_camera(e, v, &cam, 0);
    shoot(e, v, 2, px);
    CHECK(!memcmp(px, px2, sizeof px) && ndiag == before, "and draws again, the same picture");
    // a toolkit that still believes its own context current draws in
    // brayer's (SDL's accelerated surface after br_hostgl_current): it
    // leaves an error and its pixel-store state
    void (*bindbuf)(unsigned, unsigned) = (void (*)(unsigned, unsigned))glproc(0, "glBindBuffer");
    void (*pstore)(unsigned, int) = (void (*)(unsigned, int))glproc(0, "glPixelStorei");
    bindbuf(0x8892, 4000);   // a name brayer's context never made: INVALID_OPERATION
    pstore(0x0D02, W + 7);   // PACK_ROW_LENGTH
    pstore(0x0D03, 3);       // PACK_SKIP_ROWS
    pstore(0x0CF2, 13);      // UNPACK_ROW_LENGTH
    shoot(e, v, 2, px);
    CHECK(!memcmp(px, px2, sizeof px) && ndiag == before + 1, "another renderer's error and pixel store: the same picture, said once (%d)",
          ndiag - before);
    ndiag = before;
    destroy(dpy, other);
    br_freechain(&a);
    dlclose(lib);
}

// Drawing into the host's framebuffer gives the picture the view's own
// texture holds.
static void test_to_framebuffer(void)
{
    br_arena a = br_newarena(1 << 24);
    br_engine *e = mk(&a);
    scene_spheres(e, 0x2f6fb0);
    br_light_make(e, &(br_lightdesc){.kind = BR_SUN, .direction = {-0.4f, -0.6f, -0.7f}, .intensity = 3});
    void (*createtex)(unsigned, int, unsigned *) = (void (*)(unsigned, int, unsigned *))glproc(0, "glCreateTextures");
    void (*storage)(unsigned, int, unsigned, int, int) = (void (*)(unsigned, int, unsigned, int, int))glproc(0, "glTextureStorage2D");
    void (*createfb)(int, unsigned *) = (void (*)(int, unsigned *))glproc(0, "glCreateFramebuffers");
    void (*attach)(unsigned, unsigned, unsigned, int) = (void (*)(unsigned, unsigned, unsigned, int))glproc(0, "glNamedFramebufferTexture");
    void (*getimg)(unsigned, int, unsigned, unsigned, int, void *) = (void (*)(unsigned, int, unsigned, unsigned, int, void *))glproc(0, "glGetTextureImage");
    unsigned tex, fb;
    createtex(0x0DE1, 1, &tex);
    storage(tex, 1, 0x8058, W, H);   // a plain RGBA8 target
    createfb(1, &fb);
    attach(fb, 0x8CE0, tex, 0);
    for (int path = 0; path < 2; path++) {
        br_view v = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = path ? BR_HDR | BR_SKY : BR_SKY,
                                                  .to_framebuffer = 1, .framebuffer = fb});
        br_view_set_camera(e, v, &(br_camera){.position = {0, 0, 7.5f}, .fov = 0.75f}, 0);
        shoot(e, v, 0, px);
        getimg(tex, 0, 0x1908, 0x1401, (int)sizeof px2, px2);
        int worst = 0;
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W * 4; x++) {
                int d = abs((int)px[(H - 1 - y) * W * 4 + x] - (int)px2[y * W * 4 + x]);   // GL rows are bottom first
                if (d > worst) worst = d;
            }
        CHECK(worst <= 2, "%s path: the host framebuffer differs from the view's texture by %d", path ? "HDR" : "direct", worst);
        br_view_drop(e, v);
    }
    br_freechain(&a);
}

// The options no other test reaches: layers, hidden subtrees, alpha-mask
// holes, flat shading, camera glides, render scale, 2x and 8x MSAA, ACES.
static void test_options(void)
{
    br_arena a = br_newarena(1 << 24);
    br_engine *e = mk(&a);
    br_mesh q = br_plane(e, 1, 1);
    br_quat up = br_axis_angle((br_v3){1, 0, 0}, 1.5707963f);
    br_matdesc u = {.flags = BR_MAT_UNLIT, .color = br_rgb(0xffffff)};
    br_mat white = br_mat_make(e, &u);
    br_node other = br_node_make(e, &(br_nodedesc){.mesh = q, .mat = white, .position = {-1.5f, 0, 0}, .rotation = up, .layers = 2});
    br_node parent = br_node_make(e, &(br_nodedesc){.position = {0, 0, 0}});
    br_node_make(e, &(br_nodedesc){.parent = parent, .mesh = q, .mat = white, .rotation = up});
    // a checker in alpha: holes where alpha is 0
    static uint8_t ck[64 * 64 * 4];
    for (int i = 0; i < 64 * 64; i++) { ck[i * 4] = ck[i * 4 + 1] = ck[i * 4 + 2] = 255; ck[i * 4 + 3] = (((i % 64) / 16 + (i / 64) / 16) & 1) ? 255 : 0; }
    br_matdesc m = u;
    m.alpha = BR_MASK;
    m.color_tex = br_tex_make(e, &(br_texdata){ck, 64, 64, 1});
    br_node_make(e, &(br_nodedesc){.mesh = q, .mat = br_mat_make(e, &m), .position = {1.5f, 0, 0}, .rotation = up});
    br_view v = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .layers = 1, .background = br_rgb(0x000000), .msaa = 1});
    br_camera cam = {.position = {0, 0, 5}, .ortho = 3};
    br_view_set_camera(e, v, &cam, 0);
    shoot(e, v, 0, px);
    br_v3 po = br_project(e, v, (br_v3){-1.5f, 0, 0}), pc = br_project(e, v, (br_v3){0, 0, 0});
    br_v3 h1 = br_project(e, v, (br_v3){1.5f - 0.375f, 0.375f, 0}), h2 = br_project(e, v, (br_v3){1.5f - 0.125f, 0.375f, 0});
    #define PX(p) px[((int)(p).y * W + (int)(p).x) * 4]
    CHECK(PX(po) < 10 && PX(pc) > 245, "layers: another layer's node is not drawn (%d), this layer's is (%d)", PX(po), PX(pc));
    CHECK((PX(h1) < 10) != (PX(h2) < 10), "alpha mask: holes and solid cells alternate (%d %d)", PX(h1), PX(h2));
    br_node_set_flags(e, parent, BR_HIDDEN);
    shoot(e, v, 0.1, px);
    CHECK(PX(pc) < 10, "a hidden parent hides its child (%d)", PX(pc));
    br_node_set_flags(e, other, 0);
    // a camera glide: frames needed while it glides, there at the end
    br_view_set_camera(e, v, &(br_camera){.position = {2, 0, 5}, .target = {2, 0, 0}, .ortho = 3}, 1.0f);
    br_update(e, 0.2);
    CHECK(br_wake(e) <= 0.2, "a gliding camera needs frames");
    shoot(e, v, 0.7, px);
    br_camera mid = br_view_get_camera(e, v);
    CHECK(mid.position.x > 0.1f && mid.position.x < 1.9f, "half way through the glide: x %f", mid.position.x);
    shoot(e, v, 1.3, px);
    br_camera end = br_view_get_camera(e, v);
    CHECK(fabsf(end.position.x - 2) < 1e-4f, "the glide ends where it was sent: x %f", end.position.x);
    // flat shading: every triangle one normal
    br_v3 tp[4] = {{0, 0, 0}, {1, 0, 0}, {0.5f, 1, 0.5f}, {0.5f, 0, 1}};
    uint32_t ti[12] = {0, 2, 1, 1, 2, 3, 3, 2, 0, 0, 1, 3};
    br_mesh flat = br_mesh_make(e, &(br_meshdata){.positions = tp, .nvertices = 4, .indices = ti, .nindices = 12, .flags = BR_MESH_FLAT});
    CHECK(flat.id != 0, "a flat-shaded mesh is made");
    br_node_make(e, &(br_nodedesc){.mesh = flat, .position = {2, -1, 0}});
    // render scale, MSAA 2 and 8, ACES, br_touch: each draws, without diagnostics
    int before = ndiag;
    br_viewdesc opts[4] = {{.width = W, .height = H, .scale = 0.5f, .features = BR_SKY},
                           {.width = W, .height = H, .msaa = 2},
                           {.width = W, .height = H, .msaa = 8, .tonemap = BR_TONE_ACES, .features = BR_HDR},
                           {.width = W, .height = H, .features = BR_SHADOWS | BR_REFINE, .refine_frames = 2}};
    for (int k = 0; k < 4; k++) {
        br_view_set(e, v, &opts[k]);
        br_update(e, 2 + k);
        CHECK(br_draw(e, v) == 1, "option set %d draws", k);
    }
    br_update(e, 7);
    while (br_draw(e, v)) br_update(e, 7);   // refinement done
    br_touch(e);
    br_update(e, 7);
    CHECK(br_draw(e, v) == 1, "br_touch draws again");
    CHECK(ndiag == before, "no diagnostics from the options");
    #undef PX
    br_freechain(&a);
}

// Grading (1.1): lit pixels change, display colors do not.
static void test_grading(void)
{
    br_arena a = br_newarena(1 << 24);
    br_engine *e = mk(&a);
    br_node_make(e, &(br_nodedesc){.mesh = br_sphere(e, 1, 48), .mat = sc_mat(e, 0xd04020, 0, 0.5f)});
    br_matdesc u = {.flags = BR_MAT_UNLIT, .color = br_rgb(0x30c060)};
    br_node_make(e, &(br_nodedesc){.mesh = br_plane(e, 0.6f, 0.6f), .mat = br_mat_make(e, &u), .position = {2, 0, 0},
                                    .rotation = br_axis_angle((br_v3){1, 0, 0}, 1.5707963f)});
    br_light_make(e, &(br_lightdesc){.kind = BR_SUN, .direction = {-0.4f, -0.6f, -0.7f}, .intensity = 3});
    br_view v = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .grade_saturation = -1, .vignette = 1,
                                              .background = br_rgb(0x808080)});
    br_view_set_camera(e, v, &(br_camera){.position = {1, 0, 6}, .target = {1, 0, 0}}, 0);
    shoot(e, v, 0, px);
    br_v3 sp = br_project(e, v, (br_v3){0, 0, 1}), up = br_project(e, v, (br_v3){2, 0, 0});
    uint8_t const *q = px + ((int)sp.y * W + (int)sp.x) * 4, *r = px + ((int)up.y * W + (int)up.x) * 4;
    uint8_t const *corner = px + (2 * W + 2) * 4;
    CHECK(abs(q[0] - q[1]) <= 2 && abs(q[1] - q[2]) <= 2, "saturation -1 makes a red sphere grey: %d %d %d", q[0], q[1], q[2]);
    CHECK(abs(r[0] - 0x30) <= 1 && abs(r[1] - 0xc0) <= 1 && abs(r[2] - 0x60) <= 1, "display colors are not graded: %02x%02x%02x", r[0], r[1], r[2]);
    CHECK(corner[0] == 0x80, "the background is a display color, not vignetted: %d", corner[0]);
    br_freechain(&a);
}

static void test_scenes(void)
{
    br_arena a = br_newarena(1 << 24);
    br_engine *e = mk(&a);
    sc_line_t L = scene_line(e);
    scene_line_move(e, &L, 0, 0);
    br_view v = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = BR_SHADOWS | BR_GRID});
    br_view_set_camera(e, v, &(br_camera){.position = {-14, 13, 18}, .target = {-4, 1, 0}, .fov = 0.8f}, 0);
    shoot(e, v, 1.7, px);
    golden("line", px, 1.5, 0.01);
    // shadows updated in dirty rectangles as the hoists move, frame after
    // frame, equal shadows drawn whole by a new view at the same moment
    for (int i = 0; i < 40; i++) shoot(e, v, 1.7 + i * 0.05, px);
    br_view v2 = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = BR_SHADOWS | BR_GRID});
    br_view_set_camera(e, v2, &(br_camera){.position = {-14, 13, 18}, .target = {-4, 1, 0}, .fov = 0.8f}, 0);
    br_draw(e, v2);
    br_view_read(e, v2, px2);
    int bad = 0;
    for (int i = 0; i < W * H * 4; i++) bad += abs(px[i] - px2[i]) > 2;
    CHECK(bad == 0, "partial shadow updates differ from a full redraw in %d values", bad);
    CHECK(br_view_stats(e, v).shadow_maps_drawn >= 1, "moving casters redraw a cascade");
    br_freechain(&a);

    a = br_newarena(1 << 24);
    e = mk(&a);
    br_node sel = {0};
    scene_cad(e, 3000, &sel);
    br_node_set_flags(e, sel, BR_OUTLINE2);
    v = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = BR_SHADOWS | BR_AO | BR_OUTLINE | BR_SKY});
    br_v3 lo, hi;
    br_update(e, 0);
    br_node_bounds(e, (br_node){0}, &lo, &hi);
    br_camera c = br_frame_box((br_camera){.position = {9, 7, 12}, .target = {3, 2, 3}}, (br_v3){0, 0, 0}, (br_v3){8, 8, 8}, (float)W / H);
    br_view_set_camera(e, v, &c, 0);
    shoot(e, v, 0, px);
    golden("cad", px, 1.5, 0.01);
    br_freechain(&a);

    a = br_newarena(1 << 24);
    e = mk(&a);
    scene_game(e, 300, 64, 24);
    v = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = BR_SHADOWS | BR_AO | BR_SKY | BR_BLOOM | BR_FOG,
                                       .fog_density = 0.015f, .exposure = 1.4f});
    br_view_set_camera(e, v, &(br_camera){.position = {0, 6, 22}, .target = {0, 0, 0}}, 0);
    shoot(e, v, 2.0, px);
    golden("game", px, 1.5, 0.01);
    br_freechain(&a);
}


// ---- Reference: the GPU's real-time shading against brute-force
// integration of the same model (Filament's BRDF with multiple-scattering
// compensation) on true spheres, under the procedural sky, by Monte Carlo
// on the CPU. Measures what the approximations cost: the DFG table, SH9
// for diffuse light, the prefiltered cube for specular.

static double ref_rand(uint64_t *s) { *s = *s * 6364136223846793005ull + 1442695040888963407ull; return (double)(*s >> 11) / 9007199254740992.0; }

static float ref_srgb8(float c)
{
    c = c < 0 ? 0 : c > 1 ? 1 : c;
    c = c <= 0.0031308f ? c * 12.92f : 1.055f * powf(c, 1 / 2.4f) - 0.055f;
    return c * 255;
}

typedef struct { float A, B; } ref_ab;

// split-sum terms by importance sampling (as dfg.comp), for the energy compensation
static ref_ab ref_dfg(float NoV, float a, int n, uint64_t *rs)
{
    br_v3 V = {sqrtf(1 - NoV * NoV), 0, NoV};
    double A = 0, B = 0;
    for (int i = 0; i < n; i++) {
        double u = ref_rand(rs), w = ref_rand(rs);
        double ph = 2 * 3.14159265358979 * u, ct = sqrt((1 - w) / (1 + (a * a - 1) * w)), st = sqrt(1 - ct * ct);
        br_v3 Hh = {(float)(st * cos(ph)), (float)(st * sin(ph)), (float)ct};
        float VoH = br__dot(V, Hh);
        br_v3 L = br__sub(br__mul(Hh, 2 * VoH), V);
        if (L.z <= 0 || VoH <= 0) continue;
        float a2 = a * a, gv = L.z * sqrtf(NoV * NoV * (1 - a2) + a2), gl = NoV * sqrtf(L.z * L.z * (1 - a2) + a2);
        double vis = 0.5 / (gv + gl) * 4 * L.z * VoH / Hh.z, fc = pow(1 - VoH, 5);
        A += (1 - fc) * vis;
        B += fc * vis;
    }
    ref_ab r = {(float)(A / n), (float)(B / n)};
    return r;
}

// outgoing radiance at a point with normal nn seen from direction vv
static br_v3 ref_shade(br_engine *e, br_v3 nn, br_v3 vv, br_v3 base, float metal, float rough, int n, uint64_t *rs)
{
    float pr = fmaxf(rough, 0.045f), a = pr * pr, NoV = fmaxf(br__dot(nn, vv), 1e-4f);
    br_v3 dc = br__mul(base, 1 - metal);
    br_v3 f0 = br__add(br__mul(br__v3(0.04f, 0.04f, 0.04f), 1 - metal), br__mul(base, metal));
    br_v3 t = br__norm(br__cross(fabsf(nn.y) < 0.9f ? br__v3(0, 1, 0) : br__v3(1, 0, 0), nn)), b = br__cross(nn, t);
    double d[3] = {0, 0, 0}, sp[3] = {0, 0, 0};
    for (int i = 0; i < n; i++) {
        // diffuse: cosine-weighted directions
        double u = ref_rand(rs), w = ref_rand(rs), r = sqrt(u), ph = 2 * 3.14159265358979 * w;
        br_v3 l = br__add(br__add(br__mul(t, (float)(r * cos(ph))), br__mul(b, (float)(r * sin(ph)))), br__mul(nn, (float)sqrt(1 - u)));
        br_v3 L = br__sky(e, l);
        d[0] += L.x; d[1] += L.y; d[2] += L.z;
        // specular: GGX importance sampling of the half vector
        u = ref_rand(rs); w = ref_rand(rs);
        ph = 2 * 3.14159265358979 * u;
        double ct = sqrt((1 - w) / (1 + (a * a - 1) * w)), st = sqrt(1 - ct * ct);
        br_v3 hh = br__add(br__add(br__mul(t, (float)(st * cos(ph))), br__mul(b, (float)(st * sin(ph)))), br__mul(nn, (float)ct));
        float VoH = br__dot(vv, hh);
        br_v3 ll = br__sub(br__mul(hh, 2 * VoH), vv);
        float NoL = br__dot(nn, ll);
        if (NoL <= 0 || VoH <= 0) continue;
        float a2 = a * a, gv = NoL * sqrtf(NoV * NoV * (1 - a2) + a2), gl = NoV * sqrtf(NoL * NoL * (1 - a2) + a2);
        double vis = 0.5 / (gv + gl) * 4 * NoL * VoH / (float)ct, fc = pow(1 - VoH, 5);
        br_v3 Ls = br__sky(e, ll);
        float fr[3] = {f0.x, f0.y, f0.z}, Lv[3] = {Ls.x, Ls.y, Ls.z};
        for (int k = 0; k < 3; k++) sp[k] += (fc + fr[k] * (1 - fc)) * vis * Lv[k];
    }
    ref_ab ab = ref_dfg(NoV, a, 4096, rs);
    float fr[3] = {f0.x, f0.y, f0.z}, dd[3] = {dc.x, dc.y, dc.z}, o[3];
    for (int k = 0; k < 3; k++) {
        float ecomp = 1 + f0.y * (1 / fmaxf(ab.A + ab.B, 1e-4f) - 1);
        o[k] = (float)(dd[k] * d[k] / n + sp[k] / n * ecomp);
        (void)fr;
    }
    return br__v3(o[0], o[1], o[2]);
}

static void test_reference(void)
{
    br_arena a = br_newarena(1 << 24);
    br_engine *e = mk(&a);
    uint32_t col = 0xc8402a;
    scene_spheres(e, col);
    br_view vh = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = BR_HDR, .tonemap = BR_TONE_LINEAR, .msaa = 1});
    br_view_set_camera(e, vh, &(br_camera){.position = {0, 0, 7.5f}, .fov = 0.75f}, 0);
    shoot(e, vh, 0, px);
    br__view *v = br__viewp(e, vh);
    br__cammats cm = br__cammat(v, W, H, 0, 0);
    br_v4 base4 = br_rgb(col);
    br_v3 base = {base4.x, base4.y, base4.z};
    uint64_t rs = 7;
    double err[2][7], worst = 0, sum = 0;
    int cnt = 0;
    memset(err, 0, sizeof err);
    for (int m = 0; m < 2; m++)
        for (int r = 0; r < 7; r++) {
            br_v3 c = {(float)r - 3, 0.5f - (float)m, 0};
            int npts = 0;
            for (int s2 = 0; s2 < 9; s2++) {
                // points across the sphere: centre and a ring at 60% of the radius
                float ang = (float)s2 * 0.785398f, rr = s2 == 0 ? 0 : 0.6f * 0.42f;
                br_v3 p = br__add(c, br__v3(rr * cosf(ang), rr * sinf(ang), 0.3f));
                br_v3 sp = br_project(e, vh, p);
                int x = (int)sp.x, y = (int)sp.y;
                br_v3 o, d;
                br__ray(&cm, (float)x + 0.5f, (float)y + 0.5f, &o, &d);
                br_v3 oc = br__sub(o, c);
                float bq = br__dot(oc, d), cq = br__dot(oc, oc) - 0.42f * 0.42f, disc = bq * bq - cq;
                if (disc <= 0) continue;
                br_v3 hit = br__add(o, br__mul(d, -bq - sqrtf(disc)));
                br_v3 nn = br__norm(br__sub(hit, c)), vv = br__mul(d, -1);
                br_v3 L = ref_shade(e, nn, vv, base, (float)m, (float)r / 6.0f, 20000, &rs);
                uint8_t const *q = px + (y * W + x) * 4;
                float want[3] = {ref_srgb8(L.x), ref_srgb8(L.y), ref_srgb8(L.z)};
                for (int k = 0; k < 3; k++) {
                    double dd = fabs(q[k] - want[k]);
                    err[m][r] += dd;
                    sum += dd;
                    if (dd > worst) worst = dd;
                    cnt++;
                }
                npts++;
            }
            err[m][r] /= npts * 3;
        }
    printf("  reference (sky light, 20000 samples a point; mean |diff| in 8-bit sRGB per roughness 0..1):\n");
    for (int m = 0; m < 2; m++) {
        printf("    %s", m ? "metal     " : "dielectric");
        for (int r = 0; r < 7; r++) printf(" %5.2f", err[m][r]);
        printf("\n");
    }
    printf("    overall mean %.2f, worst %.1f of 255\n", sum / cnt, worst);
    CHECK(sum / cnt < 4 && worst < 16, "real-time shading strays from the reference: mean %.2f worst %.1f", sum / cnt, worst);
    // white furnace: a white metal in a white world is white at every roughness
    br_freechain(&a);
    a = br_newarena(1 << 24);
    e = mk(&a);
    br_env_set(e, &(br_envdesc){.kind = BR_ENV_COLOR, .zenith = {1, 1, 1}});
    br_mesh sph = br_sphere(e, 0.42f, 64);
    for (int r = 0; r < 7; r++)
        br_node_make(e, &(br_nodedesc){.mesh = sph, .mat = sc_mat(e, 0xffffff, 1, r ? (float)r / 6.0f : 0.01f), .position = {(float)r - 3, 0, 0}});
    vh = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = BR_HDR, .tonemap = BR_TONE_LINEAR, .msaa = 1,
                                        .background = {0.5f, 0, 0, 1}});
    br_view_set_camera(e, vh, &(br_camera){.position = {0, 0, 7.5f}, .fov = 0.75f}, 0);
    shoot(e, vh, 0, px);
    int fw = 0;
    for (int r = 0; r < 7; r++) {
        br_v3 sp = br_project(e, vh, (br_v3){(float)r - 3, 0, 0.42f});
        uint8_t const *q = px + ((int)sp.y * W + (int)sp.x) * 4;
        for (int k = 0; k < 3; k++) fw = fw > 255 - q[k] ? fw : 255 - q[k];
    }
    printf("  white furnace: metals at every roughness within %d of 255\n", fw);
    CHECK(fw <= 4, "white furnace: energy lost, %d of 255", fw);
    br_freechain(&a);
}

// The short way (1.4): br_start without a window, the one-call helpers,
// br_snap refining to the end; material code that calls br_time() keeps
// the view drawing, and stops when no material uses it.
static void test_short_way(void)
{
    br_engine *e = br_start(0, 160, 90);
    CHECK(e && !br_start(0, 16, 16), "br_start: one at a time");
    CHECK(br_frame(e) == 0, "br_frame without a window returns 0");
    br_add(e, br_plane(e, 8, 8), br_paint(e, 0x9aa0a6, 0.8f, 0), (br_v3){0, 0, 0});
    br_node box = br_add(e, br_box(e, (br_v3){1, 1, 1}), br_paint(e, 0xe8853a, 0.4f, 0), (br_v3){0, 0.5f, 0});
    br_node ball = br_add(e, br_sphere(e, 0.3f, 0), br_paint(e, 0xd8d8e0, 0.2f, 1), (br_v3){1, 1, 0});
    br_spin(e, box, (br_v3){0, 1, 0});
    br_bob(e, ball, (br_v3){0, 0.25f, 0}, 2);
    br_glide(e, ball, (br_v3){-1, 1, 0}, 1);   // replaces the bob
    br_sun(e, (br_v3){-0.4f, -1, -0.3f});
    br_look(e, (br_v3){2, 2, 3}, (br_v3){0, 0.4f, 0});
    CHECK(br_snap(e, ".work/short.png", 1.5), "br_snap");
    br_v4 q = br_shown(e, box, BR_ROT), p = br_shown(e, ball, BR_POS);
    br_stats st = br_view_stats(e, br_main_view(e));
    CHECK(fabsf(2 * acosf(fminf(fabsf(q.w), 1)) - 1.5f) < 1e-3f && fabsf(p.x + 1) < 1e-4f && fabsf(p.y - 1) < 1e-4f,
          "br_spin, br_glide: angle %.4f, position %.3f %.3f", 2 * acosf(fminf(fabsf(q.w), 1)), p.x, p.y);
    CHECK(st.frames_drawn == 17, "br_snap refines to the end: %lld frames", (long long)st.frames_drawn);
    br_arena a = br_newarena(1 << 20);
    br_str f = br_readfile(&a, ".work/short.png");
    br_texdata t;
    CHECK(f.data && br_png_decode(&a, f, &t) && t.width == 160 && t.height == 90, "br_snap's PNG");
    br_freechain(&a);
    // a material whose code calls br_time(): drawn at every new time
    br_stop(e, box, BR_ROT);
    br_mat pulse = br_mat_make(e, &(br_matdesc){.shader = br_shader_make(e,
        BR_S("void br_surface(inout br_surf s) { s.emissive += vec3(0.5 + 0.5 * sin(br_time())); }"), BR_S(""))});
    br_add(e, br_box(e, (br_v3){0.3f, 0.3f, 0.3f}), pulse, (br_v3){1, 0.15f, 1});
    int drawn = 0;
    for (int i = 0; i < 40; i++) {
        br_update(e, 2 + i * 0.02);
        drawn += br_draw(e, br_main_view(e));
    }
    CHECK(drawn == 40 && br_wake(e) <= 2.8, "timed material code: %d of 40 frames drawn", drawn);
    br_mat_drop(e, pulse);
    for (int i = 0; i < 40; i++) {
        br_update(e, 3 + i * 0.02);
        br_draw(e, br_main_view(e));
    }
    CHECK(br_wake(e) > 1e300, "no timed material left: wake never");
    br_end(e);
    CHECK((e = br_start(0, 16, 16)) != 0, "br_start after br_end");
    br_end(e);
}

static void test_png(void)
{
    br_arena a = br_newarena(1 << 20);
    static uint8_t img[37 * 23 * 4];
    for (int i = 0; i < 37 * 23 * 4; i++) img[i] = (uint8_t)(i * 31 + (i >> 5));
    br_writepng(".work/rt.png", 37, 23, img);
    br_texdata t;
    br_str s = br_readfile(&a, ".work/rt.png");
    CHECK(s.data && br_png_decode(&a, s, &t) && t.width == 37 && t.height == 23 && !memcmp(t.rgba, img, sizeof img), "PNG round trip");
    br_freechain(&a);
}

// A lost context (1.6, WebGL's webglcontextlost): every GPU object is
// forgotten, the engine draws nothing while lost but goes on (a mesh, a
// texture and a node made meanwhile), and br_gpu_restore rebuilds the
// GPU side from the copies kept: the picture is the one an engine that
// never lost its context draws, to the bit. (Natively the old objects are
// leaked, as a dead context's are.)
static void lost_scene(br_engine *e, b32 late)
{
    static float img[64 * 32 * 3];
    for (int i = 0; i < 64 * 32; i++) {
        img[i * 3] = i < 1024 ? 0.2f : 0.5f;
        img[i * 3 + 1] = i < 1024 ? 0.35f : 0.4f;
        img[i * 3 + 2] = i < 1024 ? 0.8f : 0.3f;
    }
    br_env_set(e, &(br_envdesc){.kind = BR_ENV_IMAGE, .pixels = img, .width = 64, .height = 32});
    scene_shaders(e);
    br_v3 lp[4] = {{-2, 0.05f, 1.5f}, {2, 0.05f, 1.5f}, {2, 0.05f, 1.5f}, {2, 1.5f, 1.5f}};
    br_node_make(e, &(br_nodedesc){.mesh = br_mesh_make(e, &(br_meshdata){.positions = lp, .nvertices = 4, .flags = BR_MESH_LINES}),
                                   .mat = br_mat_make(e, &(br_matdesc){.color = {1, 0.8f, 0.1f, 1}, .flags = BR_MAT_UNLIT, .line_width = 3})});
    if (late) {
        br_mat m = br_mat_make(e, &(br_matdesc){.color_tex = sc_tiles(e, 0x40a0e0, 0, 7), .roughness = 0.4f});
        br_node_make(e, &(br_nodedesc){.mesh = br_box(e, (br_v3){0.5f, 0.5f, 0.5f}), .mat = m, .position = {1.4f, 0.25f, 0.9f}});
    }
}

static void test_lost(void)
{
    br_arena a = br_newarena(1 << 24), b = br_newarena(1 << 24);
    br_host h = {.glproc = glproc, .diag = diag};
    br_desc d = {.max_nodes = 2000, .restorable = 1};
    br_viewdesc vd = {.width = W, .height = H, .features = BR_SHADOWS | BR_AO | BR_SKY | BR_BLOOM, .msaa = 4};
    br_camera cam = {.position = {0.1f, 2.4f, 5.0f}, .target = {0, 0.45f, -0.2f}};
    br_engine *e = br_new(&a, &d, &h);
    lost_scene(e, 0);
    br_view v = br_view_make(e, &vd);
    br_view_set_camera(e, v, &cam, 0);
    shoot(e, v, 0.3, px);
    br_gpu_lost(e);
    br_update(e, 0.3);
    CHECK(br_draw(e, v) == 0 && br_view_read(e, v, px) == 0, "lost: nothing drawn or read");
    br_mat m = br_mat_make(e, &(br_matdesc){.color_tex = sc_tiles(e, 0x40a0e0, 0, 7), .roughness = 0.4f});   // made while lost
    br_node_make(e, &(br_nodedesc){.mesh = br_box(e, (br_v3){0.5f, 0.5f, 0.5f}), .mat = m, .position = {1.4f, 0.25f, 0.9f}});
    CHECK(br_gpu_restore(e) == 1, "restored");
    shoot(e, v, 0.3, px);
    br_engine *f = br_new(&b, &d, &h);   // the same scene, never lost
    lost_scene(f, 1);
    br_view w = br_view_make(f, &vd);
    br_view_set_camera(f, w, &cam, 0);
    shoot(f, w, 0.3, px2);
    int worst = 0;
    for (int i = 0; i < W * H * 4; i++) if (abs(px[i] - px2[i]) > worst) worst = abs(px[i] - px2[i]);
    printf("  lost and restored: worst difference %d of 255 from a scene never lost\n", worst);
    CHECK(worst == 0, "restored picture differs from the never-lost one by %d", worst);
    br_free(f);
    br_freechain(&b);
    // without copies kept: said, and the engine stays without a GPU
    br_engine *g = br_new(&b, &(br_desc){.max_nodes = 100, .restorable = -1}, &h);
    br_gpu_lost(g);
    int n0 = ndiag;
    CHECK(br_gpu_restore(g) == 0 && ndiag == n0 + 1, "no copies: br_gpu_restore says so");
    ndiag = n0;
    br_freechain(&b);
    br_free(e);
    br_freechain(&a);
}

// br_view_warm (1.6): every program the first picture uses is begun ahead
// (none left for br_draw to build), and the picture is the same.
static void test_warm(void)
{
    struct { void (*scene)(br_engine *); uint32_t feat; } const k[] = {
        {scene_shaders, BR_SHADOWS | BR_AO | BR_SKY | BR_BLOOM},
        {scene_studio, BR_SHADOWS | BR_AO | BR_SKY | BR_PREPASS | BR_HDR | BR_BLOOM | BR_OUTLINE | BR_GRID},
    };
    for (int i = 0; i < 2; i++) {
        br_arena a = br_newarena(1 << 24);
        br_engine *e = mk(&a);
        k[i].scene(e);
        br_view v = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = k[i].feat});
        br_view_set_camera(e, v, &(br_camera){.position = {1.5f, 2.6f, 5.5f}, .target = {0, 0.4f, 0}}, 0);
        double t0 = br_hostclock(0);
        int polls = 1, previews = 0;
        // drawn while warming: a preview, once its own programs are built
        br_update(e, 0.3);
        while (!br_view_warm(e, v) && br_hostclock(0) - t0 < 20) {
            polls++;
            if (br_draw(e, v) && !previews++) br_view_read(e, v, pv);
        }
        int32_t n0 = e->gl->nprogs;
        br_draw(e, v);
        br_view_read(e, v, px);
        br_arena b = br_newarena(1 << 24);   // the same, unwarmed
        br_engine *f = mk(&b);
        k[i].scene(f);
        br_view w = br_view_make(f, &(br_viewdesc){.width = W, .height = H, .features = k[i].feat});
        br_view_set_camera(f, w, &(br_camera){.position = {1.5f, 2.6f, 5.5f}, .target = {0, 0.4f, 0}}, 0);
        br_update(f, 0.3);
        br_draw(f, w);
        br_view_read(f, w, px2);
        CHECK(!memcmp(px, px2, sizeof px), "warmed and unwarmed pictures differ");
        // the preview: the same scene (near the full picture), not it
        double dsum = 0;
        for (int j = 0; j < W * H * 4; j++) dsum += abs((int)pv[j] - (int)px[j]);
        dsum /= W * H * 4;
        printf("  preview: %d drawn while warming, mean %.1f of 255 from the full picture\n", previews, dsum);
        CHECK(previews >= 1 && dsum > 0.5 && dsum < 25, "preview: %d drawn, mean difference %.1f", previews, dsum);
        br_free(f);
        br_freechain(&b);
        printf("  warm: %d programs in %.0f ms (%d polls); the first picture built %d more\n", n0,
               (br_hostclock(0) - t0) * 1e3, polls, e->gl->nprogs - n0);
        CHECK(e->gl->nprogs == n0 && e->gl->npend == 0, "warm missed %d programs", e->gl->nprogs - n0);
        br_free(e);
        br_freechain(&a);
    }
}

int main(int argc, char **argv)
{
    update = argc > 1 && !strcmp(argv[1], "-update");
    mkdir(".work", 0755);   // pictures and diffs go there
    glproc = br_hostgl();
    if (!glproc) {
        printf("render: no headless OpenGL 4.5; skipped\n");
        return 0;
    }
    printf("render on %s\n", br_hostgl_renderer());
    test_png();
    test_hello();
    test_studio();
    test_shaders();
    test_spheres();
    test_features();
    test_display_colors();
    test_scenes();
    test_extensions();
    test_spot_shadow();
    test_env_image();
    test_to_framebuffer();
    test_async_read();
    test_foreign_context();
    test_options();
    test_grading();
    test_reference();
    test_short_way();
    test_lost();
    test_warm();
    CHECK(ndiag == 0, "%d diagnostics", ndiag);
    printf("render: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
