// alley.c: a game-like night scene. A cobbled alley between plaster walls,
// lit by street lamps, lit windows, a fire in a barrel stove and a swarm
// of glowing drones, each a moving point light; height fog catches the
// light and bright things bloom. The camera drifts down the alley on a
// looping path. Props are CC0 models from Poly Haven.
#include "common/app.h"

enum { ALLEY_DRONES = 12, CMD_FOG = 1, CMD_DRONES };

typedef struct {
    br_light fire;
    br_node drone[ALLEY_DRONES];
    int drones_on;
} alley;

static float alley_hash(int i)
{
    uint32_t x = (uint32_t)i * 2654435761u;
    x ^= x >> 15;
    x *= 2246822519u;
    x ^= x >> 13;
    return (float)(x & 0xffffff) / 16777216.0f;
}

// A drone: an emissive sphere carrying a point light, flying a closed loop.
static void alley_drone(app *a, alley *s, int i, br_mesh m)
{
    br_engine *e = a->e;
    float h = alley_hash(i), hue = alley_hash(i + 77);
    br_v3 col = hue < 0.33f ? (br_v3){1, 0.35f, 0.1f} : hue < 0.66f ? (br_v3){0.15f, 0.55f, 1} : (br_v3){0.9f, 0.2f, 1};
    br_mat glow = br_mat_make(e, &(br_matdesc){.color = {0, 0, 0, 1}, .emissive = col, .emissive_strength = 6});
    s->drone[i] = br_node_make(e, &(br_nodedesc){.mesh = m, .mat = glow, .flags = BR_NO_SHADOW});
    br_light_make(e, &(br_lightdesc){.kind = BR_POINT, .parent = s->drone[i], .color = col, .intensity = 2.5f, .range = 5});
    // a loop of six points along the alley, then back
    float t[7], v[28];
    for (int k = 0; k < 7; k++) {
        int q = k % 6;
        t[k] = (float)k * (3.0f + 2 * h);
        v[k * 4 + 0] = (q < 3 ? -1.4f : 1.4f) * (0.5f + 0.5f * alley_hash(i * 7 + q));
        v[k * 4 + 1] = 1.6f + 2.2f * alley_hash(i * 13 + q);
        v[k * 4 + 2] = 6 - 26 * (q < 3 ? q / 3.0f : (6 - q) / 3.0f) * (0.6f + 0.4f * h);
        v[k * 4 + 3] = 0;
    }
    br_move(e, s->drone[i], BR_POS, &(br_motion){.kind = BR_PATH, .start = -h * 20, .times = t, .values = v, .nkeys = 7,
                                                   .interp = 0, .loop = 1});
}

static void alley_init(app *a)
{
    br_engine *e = a->e;
    alley *s = a->state = calloc(1, sizeof *s);
    // night: the dusk bay, very dim, for a little sky and reflection
    app_hdr_env(a, "golden_bay", 0.06f, 1.0f, 0.0f);
    br_light_make(e, &(br_lightdesc){.kind = BR_SUN, .direction = {0.3f, -1, 0.5f}, .color = {0.5f, 0.6f, 1},
                                     .intensity = 0.15f, .shadows = 1});
    // the street and the walls
    br_node_make(e, &(br_nodedesc){.mesh = br_plane(e, 6, 40), .mat = app_texmat(a, "cobblestone_floor_08", 1.6f, br_rgb(0xa0a0a0)),
                                    .position = {0, 0, -8}});
    br_mat plaster = app_texmat(a, "clay_plaster", 2.5f, br_rgb(0xc8beb0));
    br_mat sand = app_texmat(a, "large_sandstone_blocks_01", 2.0f, br_rgb(0xb0a898));
    br_mat window = br_mat_make(e, &(br_matdesc){.color = {0, 0, 0, 1}, .emissive = {1, 0.55f, 0.22f}, .emissive_strength = 0.9f});
    br_mat frame = app_mat(a, 0x2a2420, 0, 0.6f);
    for (int side = -1; side <= 1; side += 2)
        for (int b = 0; b < 5; b++) {
            float z = 4 - b * 7.5f, hgt = 7 + 3 * alley_hash(b * 2 + side);
            br_node_make(e, &(br_nodedesc){.mesh = br_box(e, (br_v3){2, hgt, 7.4f}), .mat = (b + side) & 1 ? plaster : sand,
                                            .position = {side * 4.0f, hgt / 2, z}});
            for (int f = 0; f < 3; f++)
                for (int w = 0; w < 3; w++) {
                    if (alley_hash(b * 31 + f * 7 + w + side * 101) < 0.45f) continue;   // dark rooms
                    float y = 1.6f + f * 2.4f, wz = z - 2.4f + w * 2.4f;
                    if (y + 1.2f > hgt) continue;
                    br_node_make(e, &(br_nodedesc){.mesh = br_box(e, (br_v3){0.06f, 1.3f, 0.9f}), .mat = frame,
                                                    .position = {side * 2.99f, y, wz}});
                    br_node_make(e, &(br_nodedesc){.mesh = br_box(e, (br_v3){0.05f, 1.1f, 0.75f}), .mat = window,
                                                    .position = {side * 2.97f, y, wz}, .flags = BR_NO_SHADOW});
                }
        }
    // street lamps, two of them casting shadows
    br_mat iron = app_mat(a, 0x1a1a1c, 0.8f, 0.4f);
    br_mat bulb = br_mat_make(e, &(br_matdesc){.color = {0, 0, 0, 1}, .emissive = {1, 0.78f, 0.5f}, .emissive_strength = 40});
    for (int l = 0; l < 4; l++) {
        float z = 2 - l * 7.5f, x = (l & 1) ? 2.6f : -2.6f;
        br_node_make(e, &(br_nodedesc){.mesh = br_cylinder(e, 0.06f, 3.6f, 16), .mat = iron, .position = {x, 0, z}});
        br_node_make(e, &(br_nodedesc){.mesh = br_box(e, (br_v3){0.7f, 0.05f, 0.08f}), .mat = iron,
                                        .position = {x * 0.88f, 3.55f, z}});
        br_node_make(e, &(br_nodedesc){.mesh = br_sphere(e, 0.12f, 24), .mat = bulb, .position = {x * 0.78f, 3.42f, z},
                                        .flags = BR_NO_SHADOW});
        br_light_make(e, &(br_lightdesc){.kind = BR_POINT, .position = {x * 0.78f, 3.3f, z}, .color = {1, 0.72f, 0.45f},
                                         .intensity = 9, .range = 11, .shadows = l < 2});
    }
    // props
    app_model(a, "barrel_stove", (br_v3){-1.9f, 0, -1.5f}, 0.3f, 1);
    app_model(a, "Barrel_01", (br_v3){-2.3f, 0, -2.5f}, 1.0f, 1);
    app_model(a, "Barrel_01", (br_v3){-2.4f, 0, -3.2f}, 2.2f, 1);
    app_model(a, "metal_trash_can", (br_v3){2.3f, 0, -5.5f}, -1.5708f, 1);
    app_model(a, "fire_hydrant", (br_v3){2.4f, 0, 0.2f}, -1.2f, 0.9f);
    app_model(a, "concrete_road_barrier", (br_v3){0.6f, 0, -13}, 0.25f, 1);
    app_model(a, "WetFloorSign_01", (br_v3){1.2f, 0, -3.0f}, 0.8f, 1);
    // the fire in the stove: a warm light that flickers (set each frame)
    s->fire = br_light_make(e, &(br_lightdesc){.kind = BR_POINT, .position = {-1.9f, 1.05f, -1.5f}, .color = {1, 0.45f, 0.12f},
                                               .intensity = 6, .range = 7, .shadows = 1});
    br_mat flame = br_mat_make(e, &(br_matdesc){.color = {0, 0, 0, 1}, .emissive = {1, 0.4f, 0.08f}, .emissive_strength = 8});
    br_node fl = br_node_make(e, &(br_nodedesc){.mesh = br_cone(e, 0.12f, 0.2f, 16), .mat = flame, .position = {-1.9f, 0.84f, -1.5f},
                                                 .flags = BR_NO_SHADOW});
    br_move(e, fl, BR_SCALE, &(br_motion){.kind = BR_WAVE, .from = {1, 1, 1, 0}, .amp = {0.08f, 0.25f, 0.08f, 0}, .period = 0.37f});
    // drones
    br_mesh dm = br_sphere(e, 0.09f, 16);
    for (int i = 0; i < ALLEY_DRONES; i++) alley_drone(a, s, i, dm);
    s->drones_on = 1;

    a->vd = (br_viewdesc){.features = BR_SHADOWS | BR_AO | BR_BLOOM | BR_FOG | BR_SKY | BR_PREPASS, .tonemap = BR_TONE_ACES,
                          .exposure = 1.4f, .bloom = 0.06f, .fog_density = 0.035f, .fog_height = 0, .fog_falloff = 0.25f,
                          .fog_color = {0.05f, 0.06f, 0.09f}, .ao_radius = 0.5f, .shadow_distance = 30,
                          .grade_gain = {0.97f, 1.0f, 1.06f}, .grade_saturation = 0.1f, .vignette = 0.4f};
    br_camera keys[5] = {
        {.position = {-0.6f, 1.7f, 7}, .target = {0.2f, 1.6f, 0}, .fov = 0.95f},
        {.position = {0.5f, 1.6f, 3}, .target = {-0.4f, 1.4f, -4}, .fov = 0.95f},
        {.position = {-0.3f, 1.8f, -2}, .target = {0.3f, 1.8f, -10}, .fov = 0.95f},
        {.position = {0.4f, 2.4f, 2}, .target = {-0.6f, 1.2f, -3}, .fov = 0.95f},
        {.position = {-0.6f, 1.7f, 7}, .target = {0.2f, 1.6f, 0}, .fov = 0.95f},
    };
    float t[5] = {0, 8, 16, 24, 32};
    br_view_set_camera(e, a->view, &keys[0], 0);
    br_view_camera_path(e, a->view, keys, t, 5, 0, 1);
}

static void alley_frame(app *a, double now)
{
    alley *s = a->state;
    // flicker: a few incommensurate waves, as fire does
    float k = 1 + 0.18f * sinf((float)now * 13.1f) + 0.12f * sinf((float)now * 23.7f + 1) + 0.08f * sinf((float)now * 5.3f);
    br_lightdesc d = br_light_get(a->e, s->fire);
    d.intensity = 6 * k;
    br_light_set(a->e, s->fire, &d);
}

static void alley_command(app *a, int id)
{
    alley *s = a->state;
    if (id == CMD_FOG) {
        a->vd.features ^= BR_FOG;
        app_apply(a);
    }
    if (id == CMD_DRONES) {
        s->drones_on = !s->drones_on;
        for (int i = 0; i < ALLEY_DRONES; i++) br_node_set_flags(a->e, s->drone[i], s->drones_on ? BR_NO_SHADOW : BR_HIDDEN);
    }
}

static demo const demo_alley = {
    .name = "alley", .title = "Night alley",
    .blurb = "A game-like scene: many moving point lights, shadows, fog, bloom, a flickering fire",
    .init = alley_init, .frame = alley_frame, .command = alley_command,
    .commands = {{"Fog: on or off", CMD_FOG}, {"Drones: show or hide", CMD_DRONES}},
};

#ifndef BR_LAUNCHER
int main(int argc, char **argv)
{
    demo const *d[] = {&demo_alley};
    return app_main(d, 1, argc, argv);
}
#endif
