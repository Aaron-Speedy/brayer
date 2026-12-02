// showroom.c: materials and lighting. A row of objects on turning
// plinths (bronze, brass, glass-free ceramics, an old microscope and a
// camera), and a grid of spheres sweeping metalness and roughness, under
// a choice of HDR environments. Every surface is brayer's Filament-style
// BRDF with image-based light; the environment is also the background.
#include "common/app.h"

enum { CMD_ENV0 = 1, CMD_ENV1, CMD_ENV2, CMD_ENV3, CMD_SPIN };
static char const *const showroom_envs[4] = {"photo_studio_loft_hall", "golden_bay", "kiara_1_dawn", "spruit_sunrise"};

typedef struct {
    br_node plinth[4];
    br_light sun;
    int spinning;
} showroom;

static void showroom_env(app *a, int k)
{
    showroom *s = a->state;
    if (s->sun.id) br_light_drop(a->e, s->sun);
    float rot[4] = {0.6f, 2.4f, 1.2f, 5.0f}, in[4] = {1.0f, 1.0f, 1.2f, 0.7f};
    s->sun = app_hdr_env(a, showroom_envs[k], in[k], rot[k], 1);
}

static void showroom_spin(app *a, showroom *s, int on)
{
    s->spinning = on;
    for (int i = 0; i < 4; i++) {
        if (!s->plinth[i].id) continue;
        br_v4 q = br_shown(a->e, s->plinth[i], BR_ROT);
        if (on)
            br_move(a->e, s->plinth[i], BR_ROT, &(br_motion){.kind = BR_RATE, .start = a->now, .from = q,
                                                             .rate = {0, 0.25f * (i & 1 ? -1 : 1), 0, 0}, .blend = 1});
        else
            br_move(a->e, s->plinth[i], BR_ROT, &(br_motion){.kind = BR_HOLD, .start = a->now, .to = q, .blend = 1});
    }
}

static void showroom_init(app *a)
{
    br_engine *e = a->e;
    showroom *s = a->state = calloc(1, sizeof *s);
    showroom_env(a, 0);
    // a dark polished floor that reflects the environment
    br_node_make(e, &(br_nodedesc){.mesh = br_cylinder(e, 7, 0.02f, 96),
                                    .mat = app_mat(a, 0x202326, 0, 0.18f), .position = {0, -0.02f, 0}});
    // plinths with models
    char const *models[4] = {"bronze_ray_statue", "vintage_microscope", "Camera_01", "brass_goblets"};
    float scale[4] = {1.5f, 2.4f, 3.4f, 2.0f};
    br_mat stone = app_mat(a, 0xe8e4dc, 0, 0.55f);
    for (int i = 0; i < 4; i++) {
        float x = -2.4f + i * 1.6f;
        br_node_make(e, &(br_nodedesc){.mesh = br_cylinder(e, 0.5f, 0.5f, 64), .mat = stone, .position = {x, 0, -1.2f}});
        // the loaded model's root is the node that turns
        s->plinth[i] = app_model(a, models[i], (br_v3){x, 0.5f, -1.2f}, 0, scale[i]);
    }
    // the sphere grid: metalness down the rows, roughness along them
    br_mesh sph = br_sphere(e, 0.17f, 48);
    uint32_t colors[3] = {0xc23b22, 0xd4af37, 0xb8bcc2};
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 7; c++) {
            float rough = 0.05f + c * 0.15f, metal = r == 0 ? 0 : 1;
            br_mat m = app_mat(a, colors[r], metal, rough);
            br_node_make(e, &(br_nodedesc){.mesh = sph, .mat = m, .position = {-1.5f + c * 0.5f, 0.17f, 0.55f + r * 0.48f}});
        }
    a->vd = (br_viewdesc){.features = BR_SHADOWS | BR_AO | BR_SKY | BR_BLOOM | BR_REFINE, .tonemap = BR_TONE_NEUTRAL,
                          .shadow_distance = 14, .ao_radius = 0.3f, .bloom = 0.02f};
    br_view_set_camera(e, a->view, &(br_camera){.position = {0.3f, 2.1f, 4.6f}, .target = {0, 0.55f, -0.1f}, .fov = 0.68f}, 0);
    showroom_spin(a, s, 1);
}

static void showroom_command(app *a, int id)
{
    showroom *s = a->state;
    if (id >= CMD_ENV0 && id <= CMD_ENV3) showroom_env(a, id - CMD_ENV0);
    if (id == CMD_SPIN) showroom_spin(a, s, !s->spinning);
}

static demo const demo_showroom = {
    .name = "showroom", .title = "Material and lighting showroom",
    .blurb = "PBR materials under HDR environments: bronze, brass, ceramics, a metal and roughness sweep",
    .init = showroom_init, .command = showroom_command,
    .commands = {{"Environment: photo studio", CMD_ENV0}, {"Environment: golden bay at dusk", CMD_ENV1},
                 {"Environment: dawn", CMD_ENV2}, {"Environment: sunrise field", CMD_ENV3},
                 {"Plinths: turn or stop", CMD_SPIN}},
};

#ifndef BR_LAUNCHER
int main(int argc, char **argv)
{
    demo const *d[] = {&demo_showroom};
    return app_main(d, 1, argc, argv);
}
#endif
