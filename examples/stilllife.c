// stilllife.c: something beautiful. A still life on a terrace table at
// sunrise: brass, ceramics and fruit on oiled wood, a low sun from an HDR
// sky (taken out of the picture into a real light, so it casts long
// shadows), contact shading, a warm grade with a vignette, refinement for
// still frames, and a slow camera path. Every asset is CC0 (Poly Haven).
#include "common/app.h"

#ifndef SL_TOP
#define SL_TOP 1.01f
#endif

// A model put on the table top (y = top), turned and scaled.
static br_node sl_put(app *a, char const *name, float x, float y, float z, float yaw, float s)
{
    return app_model(a, name, (br_v3){x, y, z}, yaw, s);
}

static void stilllife_init(app *a)
{
    br_engine *e = a->e;
    // light: the sunrise sky, its sun taken out into a real, shadowing sun
    // (art direction: the sun kept at the sky's color and strength, but
    // raised to about 20 degrees and brought round to the front left, so
    // the table top catches it and the shadows run long to the back right)
    br_light sun = app_hdr_env(a, "spruit_sunrise", 0.55f, 5.34f, 1.0f);
    br_lightdesc sd = br_light_get(e, sun);
    sd.direction = (br_v3){0.62f, -0.36f, -0.70f};
    sd.intensity *= 0.55f;
    br_light_set(e, sun, &sd);
    // the terrace and the table
    br_node_make(e, &(br_nodedesc){.mesh = br_plane(e, 40, 40),
                                    .mat = app_texmat(a, "large_sandstone_blocks_01", 2.5f, br_rgb(0xffffff))});
    br_gltf table;
    app_model_g(a, "round_wooden_table_01", (br_v3){0, 0, 0}, 0, 1, &table);
    // an oiled, not lacquered, top: the wood shows instead of the sky
    for (int i = 0; i < table.nmaterials; i++) {
        br_matdesc m = br_mat_get(e, table.materials[i]);
        m.mr_tex.id = 0;
        m.metallic = 0;
        m.roughness = 0.62f;
        m.color = (br_v4){1.25f, 1.1f, 1.0f, 1};
        br_mat_set(e, table.materials[i], &m);
    }
    float top = SL_TOP;
    // a low plaster parapet behind: the terrace ends, the sky goes on
    br_mat plaster = app_texmat(a, "clay_plaster", 0.8f, br_rgb(0xd8d4cc));
    br_node_make(e, &(br_nodedesc){.mesh = br_box(e, (br_v3){9, 1.05f, 0.3f}), .mat = plaster, .position = {0, 0.525f, -1.7f}});
    br_node_make(e, &(br_nodedesc){.mesh = br_box(e, (br_v3){9.1f, 0.06f, 0.4f}), .mat = plaster, .position = {0, 1.08f, -1.7f}});
    // the arrangement on the round top, layered back to front: brass and
    // tall ceramics, then the bowl of fruit, then fruit loose on the wood
    sl_put(a, "brass_candleholders", 0.02f, top, -0.33f, 0.05f, 0.45f);
    sl_put(a, "antique_ceramic_vase_01", 0.30f, top, -0.22f, 0.6f, 0.72f);
    sl_put(a, "ceramic_vase_02", -0.32f, top, -0.18f, 1.2f, 0.7f);
    sl_put(a, "brass_vase_03", 0.47f, top, -0.02f, 0.0f, 1.25f);
    sl_put(a, "wooden_bowl_01", -0.06f, top, 0.06f, 0.4f, 1.05f);
    sl_put(a, "food_apple_01", -0.11f, top + 0.04f, 0.03f, 0.2f, 1);
    sl_put(a, "food_apple_01", 0.01f, top + 0.04f, 0.10f, 2.1f, 1);
    sl_put(a, "food_pears_asian_01", -0.05f, top + 0.065f, -0.02f, 1.0f, 0.85f);
    sl_put(a, "food_pomegranate_01", 0.22f, top, 0.15f, 0.7f, 1);
    sl_put(a, "lemon", 0.36f, top + 0.05f, 0.20f, 1.4f, 1);
    sl_put(a, "lemon", 0.42f, top + 0.05f, 0.12f, 0.3f, 1);
    sl_put(a, "food_apple_01", -0.30f, top, 0.20f, 3.0f, 1);
    // the view: shadows close in and sharp, contact shading at small scale,
    // a warm, slightly richer grade with a vignette, still frames refined;
    // textured surfaces overlap a lot here, so depth first (each pixel is
    // shaded once: on the Vega 3 it halves the main pass)
    a->vd = (br_viewdesc){.features = BR_SHADOWS | BR_AO | BR_SKY | BR_BLOOM | BR_REFINE | BR_PREPASS,
                          .tonemap = BR_TONE_ACES, .exposure = 1.0f, .shadow_size = 2048, .shadow_distance = 6,
                          .ao_radius = 0.12f, .ao_strength = 0.9f, .bloom = 0.03f, .refine_frames = 24,
                          .grade_gain = {1.04f, 1.0f, 0.94f}, .grade_saturation = 0.08f, .grade_contrast = 0.06f,
                          .vignette = 0.35f};
    br_camera keys[5] = {
        {.position = {-0.90f, SL_TOP + 0.30f, 1.05f}, .target = {0.02f, SL_TOP + 0.12f, -0.10f}, .fov = 0.47f},
        {.position = {-0.30f, SL_TOP + 0.26f, 1.20f}, .target = {0.04f, SL_TOP + 0.12f, -0.10f}, .fov = 0.46f},
        {.position = {0.30f, SL_TOP + 0.24f, 1.20f}, .target = {0.06f, SL_TOP + 0.12f, -0.10f}, .fov = 0.45f},
        {.position = {0.85f, SL_TOP + 0.27f, 0.95f}, .target = {0.06f, SL_TOP + 0.12f, -0.12f}, .fov = 0.46f},
        {.position = {1.20f, SL_TOP + 0.32f, 0.55f}, .target = {0.06f, SL_TOP + 0.12f, -0.12f}, .fov = 0.47f},
    };
    br_view_set_camera(e, a->view, &keys[1], 0);
    float t[5] = {0, 6, 12, 18, 24};
    br_view_camera_path(e, a->view, keys, t, 5, 0, 0);   // a slow dolly, once
}

static demo const demo_stilllife = {
    .name = "stilllife", .title = "Still life at golden hour",
    .blurb = "A table at sunrise: HDR sky and sun, soft shadows, contact shading, a warm grade, a slow camera",
    .init = stilllife_init,
};

#ifndef BR_LAUNCHER
int main(int argc, char **argv)
{
    demo const *d[] = {&demo_stilllife};
    return app_main(d, 1, argc, argv);
}
#endif
