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
#include "scenes.h"

static int fails, checks, update;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static int ndiag;
static void diag(void *c, br_diag const *d) { (void)c; ndiag++; printf("  diag %d: %.*s\n", d->code, (int)d->msg.len, d->msg.data); }
static void *(*glproc)(void *, char const *);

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

static uint8_t px[W * H * 4], px2[W * H * 4];

static void test_spheres(void)
{
    br_arena a = br_newarena(1 << 24);
    br_engine *e = mk(&a);
    scene_spheres(e, 0xc8402a);
    br_light_make(e, &(br_lightdesc){.kind = BR_SUN, .direction = {-0.4f, -0.6f, -0.7f}, .intensity = 3});
    br_view v = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = BR_SKY | BR_HDR});
    br_view_camera(e, v, &(br_camera){.position = {0, 0, 7.5f}, .fov = 0.75f}, 0);
    shoot(e, v, 0, px);
    golden("spheres", px, 1.5, 0.005);
    // idle: nothing changed, nothing drawn
    br_update(e, 1);
    CHECK(br_draw(e, v) == 0, "idle frame drew");
    CHECK(br_wake(e) > 1e300, "idle engine wakes never");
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
    br_view_camera(e, v, &(br_camera){.position = {3, 2.2f, 4.5f}, .target = {0, 0.4f, 0}}, 0);
    br_move(e, box, BR_ROT, &(br_motion){.kind = BR_RATE, .rate = {0, 1.5707963f, 0}});
    shoot(e, v, 0.5, px);
    golden("features", px, 1.5, 0.01);
    // same input, same pixels
    br_view v2 = br_view_make(e, &(br_viewdesc){.width = W, .height = H,
        .features = BR_SHADOWS | BR_AO | BR_SKY | BR_OUTLINE | BR_BLOOM | BR_FOG, .fog_density = 0.02f});
    br_view_camera(e, v2, &(br_camera){.position = {3, 2.2f, 4.5f}, .target = {0, 0.4f, 0}}, 0);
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
    br_matdesc d = br_matdefaults();
    d.flags = BR_MAT_UNLIT;
    uint32_t cols[4] = {0xffc857, 0x2f6fb0, 0xffffff, 0x101820};
    for (int i = 0; i < 4; i++) {
        d.color = br_rgb(cols[i]);
        br_node_make(e, &(br_nodedesc){.mesh = br_plane(e, 1, 1), .mat = br_material(e, &d), .position = {(float)i * 1.2f - 1.8f, 0, 0},
                                        .rotation = br_axis_angle((br_v3){1, 0, 0}, 1.5707963f)});
    }
    for (int path = 0; path < 2; path++) {
        br_view v = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = path ? BR_HDR | BR_BLOOM : 0,
                                                  .background = br_rgb(0x203040)});
        br_view_camera(e, v, &(br_camera){.position = {0, 0, 5}, .ortho = 3}, 0);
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

static void test_scenes(void)
{
    br_arena a = br_newarena(1 << 24);
    br_engine *e = mk(&a);
    sc_line_t L = scene_line(e);
    scene_line_move(e, &L, 0, 0);
    br_view v = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = BR_SHADOWS | BR_GRID});
    br_view_camera(e, v, &(br_camera){.position = {-14, 13, 18}, .target = {-4, 1, 0}, .fov = 0.8f}, 0);
    shoot(e, v, 1.7, px);
    golden("line", px, 1.5, 0.01);
    // shadows updated in dirty rectangles as the hoists move, frame after
    // frame, equal shadows drawn whole by a new view at the same moment
    for (int i = 0; i < 40; i++) shoot(e, v, 1.7 + i * 0.05, px);
    br_view v2 = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = BR_SHADOWS | BR_GRID});
    br_view_camera(e, v2, &(br_camera){.position = {-14, 13, 18}, .target = {-4, 1, 0}, .fov = 0.8f}, 0);
    br_draw(e, v2);
    br_view_read(e, v2, px2);
    int bad = 0;
    for (int i = 0; i < W * H * 4; i++) bad += abs(px[i] - px2[i]) > 2;
    CHECK(bad == 0, "partial shadow updates differ from a full redraw in %d values", bad);
    CHECK(br_view_stats(e, v).shadow_cascades_drawn >= 1, "moving casters redraw a cascade");
    br_freechain(&a);

    a = br_newarena(1 << 24);
    e = mk(&a);
    br_node sel = {0};
    scene_cad(e, 3000, &sel);
    br_node_flags(e, sel, BR_OUTLINE2);
    v = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = BR_SHADOWS | BR_AO | BR_OUTLINE | BR_SKY});
    br_v3 lo, hi;
    br_update(e, 0);
    br_node_bounds(e, (br_node){0}, &lo, &hi);
    br_camera c = br_frame_box((br_camera){.position = {9, 7, 12}, .target = {3, 2, 3}}, (br_v3){0, 0, 0}, (br_v3){8, 8, 8}, (float)W / H);
    br_view_camera(e, v, &c, 0);
    shoot(e, v, 0, px);
    golden("cad", px, 1.5, 0.01);
    br_freechain(&a);

    a = br_newarena(1 << 24);
    e = mk(&a);
    scene_game(e, 300, 64, 24);
    v = br_view_make(e, &(br_viewdesc){.width = W, .height = H, .features = BR_SHADOWS | BR_AO | BR_SKY | BR_BLOOM | BR_FOG,
                                       .fog_density = 0.015f, .exposure = 1.4f});
    br_view_camera(e, v, &(br_camera){.position = {0, 6, 22}, .target = {0, 0, 0}}, 0);
    shoot(e, v, 2.0, px);
    golden("game", px, 1.5, 0.01);
    br_freechain(&a);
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

int main(int argc, char **argv)
{
    update = argc > 1 && !strcmp(argv[1], "-update");
    glproc = br_hostgl();
    if (!glproc) {
        printf("render: no headless OpenGL 4.5; skipped\n");
        return 0;
    }
    printf("render on %s\n", br_hostgl_renderer());
    test_png();
    test_spheres();
    test_features();
    test_display_colors();
    test_scenes();
    CHECK(ndiag == 0, "%d diagnostics", ndiag);
    printf("render: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
