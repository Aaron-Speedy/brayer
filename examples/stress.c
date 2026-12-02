// stress.c: a large scene. A procedural city of up to 120,000 nodes (a
// few shared meshes, drawn instanced), with traffic: a thousand cars on
// stated paths. Brayer culls in blocks, sorts by mesh and material, and
// draws each batch with one multi-draw call; the stats overlay shows how
// many nodes are drawn and culled as the camera flies over.
#include "common/app.h"

enum { CMD_CULL = 1 };
typedef struct { int n; } stress;

static uint32_t stress_rng(uint32_t *s)
{
    *s ^= *s << 13;
    *s ^= *s >> 17;
    *s ^= *s << 5;
    return *s;
}
static float stress_f(uint32_t *s) { return (float)(stress_rng(s) & 0xffffff) / 16777216.0f; }

static void stress_build(app *a, int n)
{
    br_engine *e = a->e;
    stress *st = a->state;
    st->n = n;
    br_env_set(e, &(br_envdesc){.kind = BR_ENV_SKY, .zenith = {0.18f, 0.32f, 0.62f}, .horizon = {0.75f, 0.72f, 0.68f},
                                .ground = {0.2f, 0.19f, 0.18f}});
    br_light_make(e, &(br_lightdesc){.kind = BR_SUN, .direction = {0.6f, -0.55f, -0.5f}, .color = {1, 0.93f, 0.82f},
                                     .intensity = 3.2f, .shadows = 1});
    br_mesh cube = br_box(e, (br_v3){1, 1, 1});
    br_mesh car = br_box(e, (br_v3){1.8f, 0.7f, 0.9f});
    br_mesh tree = br_sphere(e, 1, 10);
    br_mat facade[6];
    uint32_t fc[6] = {0x8c96a0, 0xb8ad9c, 0x6b7680, 0xd0ccc4, 0x5a6470, 0x9a8878};
    for (int i = 0; i < 6; i++) facade[i] = app_mat(a, fc[i], i == 4 ? 0.6f : 0.05f, i == 4 ? 0.25f : 0.7f);
    br_mat green = app_mat(a, 0x3f6b35, 0, 0.9f), road = app_mat(a, 0x2b2d30, 0, 0.85f);
    br_mat carm[4] = {app_mat(a, 0xb02020, 0.6f, 0.3f), app_mat(a, 0xe8e8e8, 0.6f, 0.3f), app_mat(a, 0x2050a0, 0.6f, 0.3f),
                      app_mat(a, 0x202020, 0.6f, 0.3f)};
    int side = 1;
    while (side * side * 4 < n) side++;   // blocks per side, about four buildings each
    float pitch = 24, span = side * pitch;
    br_node_make(e, &(br_nodedesc){.mesh = br_plane(e, span + 200, span + 200), .mat = road, .flags = BR_NO_PICK});
    uint32_t rng = 12345;
    int made = 0;
    for (int bz = 0; bz < side && made < n; bz++)
        for (int bx = 0; bx < side && made < n; bx++) {
            float cx = (bx - side / 2.0f) * pitch, cz = (bz - side / 2.0f) * pitch;
            float d = sqrtf(cx * cx + cz * cz) / (span * 0.5f);
            if (stress_f(&rng) < 0.08f) {   // a park
                for (int t = 0; t < 4 && made < n; t++, made++)
                    br_node_make(e, &(br_nodedesc){.mesh = tree, .mat = green,
                                                    .position = {cx - 6 + 12 * stress_f(&rng), 2.5f, cz - 6 + 12 * stress_f(&rng)},
                                                    .scale = {2.5f, 2.5f, 2.5f}});
                continue;
            }
            for (int q = 0; q < 4 && made < n; q++, made++) {
                float w = 6 + 3 * stress_f(&rng), dd = 6 + 3 * stress_f(&rng);
                float h = (3 + 14 * stress_f(&rng) + 60 * powf(stress_f(&rng), 6)) * (1.4f - fminf(d, 1.0f));
                float x = cx + ((q & 1) ? 5 : -5), z = cz + ((q & 2) ? 5 : -5);
                br_node_make(e, &(br_nodedesc){.mesh = cube, .mat = facade[stress_rng(&rng) % 6],
                                                .position = {x, h / 2, z}, .scale = {w, h, dd}});
            }
        }
    // traffic: cars driving the streets, each a stated looping path
    int cars = n / 100;
    for (int c = 0; c < cars; c++) {
        int alongx = c & 1;
        float lane = (float)((int)(stress_rng(&rng) % (uint32_t)side) - side / 2) * pitch + pitch / 2 + ((c & 2) ? 1.2f : -1.2f);
        float t[2] = {0, span / (8 + 6 * stress_f(&rng))};
        float v[8];
        float a0 = -span / 2, a1 = span / 2;
        if (c & 2) { float tmp = a0; a0 = a1; a1 = tmp; }
        if (alongx) { v[0] = a0; v[1] = 0.35f; v[2] = lane; v[4] = a1; v[5] = 0.35f; v[6] = lane; }
        else { v[0] = lane; v[1] = 0.35f; v[2] = a0; v[4] = lane; v[5] = 0.35f; v[6] = a1; }
        v[3] = v[7] = 0;
        br_node cn = br_node_make(e, &(br_nodedesc){.mesh = car, .mat = carm[c & 3],
                                                     .rotation = br_axis_angle((br_v3){0, 1, 0}, alongx ? 0 : 1.5708f)});
        br_move(e, cn, BR_POS, &(br_motion){.kind = BR_PATH, .start = -stress_f(&rng) * t[1], .times = t, .values = v, .nkeys = 2,
                                             .loop = 1});
    }
    // a slow flight over the city
    br_camera k[5];
    float tt[5];
    for (int i = 0; i < 5; i++) {
        float ang = (float)i * 1.5708f, r = span * 0.42f;
        k[i] = (br_camera){.position = {r * cosf(ang), 110 + 40 * (i & 1), r * sinf(ang)},
                           .target = {r * 0.45f * cosf(ang + 0.6f), 0, r * 0.45f * sinf(ang + 0.6f)}, .fov = 0.9f, .far = 0};
        tt[i] = (float)i * 15;
    }
    br_view_set_camera(e, a->view, &k[0], 0);
    br_view_camera_path(e, a->view, k, tt, 5, 0, 1);
}

static void stress_init(app *a)
{
    a->state = calloc(1, sizeof(stress));
    stress_build(a, 100000);
    a->vd = (br_viewdesc){.features = BR_SHADOWS | BR_SKY | BR_FOG, .fog_density = 0.0025f, .fog_falloff = 0.02f,
                          .shadow_distance = 400, .min_pixels = 1.0f, .msaa = 4};
}

static void stress_command(app *a, int id)
{
    if (id == CMD_CULL) {
        a->vd.min_pixels = a->vd.min_pixels > 0 ? 0 : 1.0f;
        app_apply(a);
        app_toast(a, a->vd.min_pixels > 0 ? "Small-feature culling on" : "Small-feature culling off");
    }
}

static demo const demo_stress = {
    .name = "stress", .title = "Large scene: a city of 100,000 nodes",
    .blurb = "Instancing, block culling, small-feature culling, a thousand cars on stated paths",
    .init = stress_init, .command = stress_command,
    .commands = {{"Small-feature culling: on or off", CMD_CULL}},
};

#ifndef BR_LAUNCHER
int main(int argc, char **argv)
{
    demo const *d[] = {&demo_stress};
    return app_main(d, 1, argc, argv);
}
#endif
