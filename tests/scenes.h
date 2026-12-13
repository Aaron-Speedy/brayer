// Scenes shared by the image tests and the benchmarks. Everything is made
// from code (no asset files), deterministically.
//
//   scene_line:   an HMI: a plating line, 40 tanks, rails, two hoists and
//                 a shuttle moving by br_move, labels as unlit quads, lines
//   scene_cad:    a CAD-like assembly: many parts of a few meshes, about
//                 2 million triangles, one part outlined
//   scene_game:   a game-like yard: 200 materials with textures, 256
//                 moving point lights, a sun, everything casts shadows
//   scene_spheres: roughness x metallic grid for image quality
#include <stdint.h>

static uint32_t sc_rng = 12345;
static inline float sc_rand(void)
{
    sc_rng = sc_rng * 1664525u + 1013904223u;
    return (float)(sc_rng >> 8) / 16777216.0f;
}

static inline br_mat sc_mat(br_engine *e, uint32_t rgb, float metal, float rough)
{
    br_matdesc d = br_mat_defaults();
    d.color = br_rgb(rgb);
    d.metallic = metal;
    d.roughness = rough;
    return br_mat_make(e, &d);
}

static inline br_node sc_box(br_engine *e, br_node parent, br_mesh box, br_mat m, float x, float y, float z, float w, float h, float d)
{
    return br_node_make(e, &(br_nodedesc){.parent = parent, .mesh = box, .mat = m, .position = {x, y + h / 2, z}, .scale = {w, h, d}});
}

typedef struct {
    br_node hoist[2], lift[2], shuttle;
    int nnodes;
} sc_line_t;

// The plating line. Motion is stated once per change, as a PLC poller
// would: hoists travel between stations at a speed, lifts go up and down.
static inline sc_line_t scene_line(br_engine *e)
{
    sc_line_t L = {0};
    br_mesh box = br_box(e, (br_v3){1, 1, 1});
    br_mesh cyl = br_cylinder(e, 0.5f, 1, 16);
    br_mat steel = sc_mat(e, 0x8a96a3, 1, 0.35f), frame = sc_mat(e, 0x3a4a5c, 0, 0.6f);
    br_mat tankm = sc_mat(e, 0x2b3f55, 0, 0.4f), floor = sc_mat(e, 0x6c7178, 0, 0.85f);
    br_matdesc lq = br_mat_defaults();
    lq.color = br_rgba(0x2a90a8b0);
    lq.alpha = BR_BLEND;
    lq.roughness = 0.08f;
    br_mat liquid = br_mat_make(e, &lq);
    br_matdesc lb = br_mat_defaults();
    lb.flags = BR_MAT_UNLIT;
    lb.color = br_rgb(0xffc857);
    br_mat label = br_mat_make(e, &lb);
    br_mat hoistm[2] = {sc_mat(e, 0x5bacff, 0, 0.45f), sc_mat(e, 0xf5b55b, 0, 0.45f)};
    br_node root = br_node_make(e, 0);
    sc_box(e, root, box, floor, 0, -0.1f, 0, 60, 0.1f, 16);
    for (int row = 0; row < 2; row++) {
        float z = row ? -3.3f : 3.3f;
        for (int s = 0; s < 20; s++) {
            float x = -26 + s * 2.7f;
            br_node t = br_node_make(e, &(br_nodedesc){.parent = root, .position = {x, 0, z}});
            sc_box(e, t, box, tankm, 0, 0, 0, 2.2f, 1.2f, 2.6f);
            sc_box(e, t, box, liquid, 0, 1.0f, 0, 2.0f, 0.1f, 2.4f);
            sc_box(e, t, box, steel, 0, 1.2f, -1.32f, 2.3f, 0.08f, 0.1f);
            sc_box(e, t, box, steel, 0, 1.2f, 1.32f, 2.3f, 0.08f, 0.1f);
            for (int p = 0; p < 3; p++)   // pipes
                br_node_make(e, &(br_nodedesc){.parent = t, .mesh = cyl, .mat = steel, .position = {-0.7f + p * 0.7f, 0, row ? 1.4f : -1.4f}, .scale = {0.12f, 1.4f, 0.12f}});
            sc_box(e, t, box, label, 0, 1.6f, row ? 1.5f : -1.5f, 0.8f, 0.25f, 0.02f);   // a label plate
        }
        for (int k = 0; k < 9; k++) {   // rail posts
            float x = -28 + k * 7;
            sc_box(e, root, box, frame, x, 0, z - 1.6f, 0.2f, 5.2f, 0.2f);
            sc_box(e, root, box, frame, x, 0, z + 1.6f, 0.2f, 5.2f, 0.2f);
        }
        sc_box(e, root, box, steel, 0, 5.2f, z - 1.6f, 58, 0.25f, 0.2f);
        sc_box(e, root, box, steel, 0, 5.2f, z + 1.6f, 58, 0.25f, 0.2f);
        // the hoist: a carriage on the rails, a lift under it, a basket
        L.hoist[row] = br_node_make(e, &(br_nodedesc){.parent = root, .position = {-20.0f + row * 10, 0, z}});
        sc_box(e, L.hoist[row], box, hoistm[row], 0, 5.3f, 0, 1.3f, 0.5f, 3.4f);
        L.lift[row] = br_node_make(e, &(br_nodedesc){.parent = L.hoist[row], .position = {0, 2.5f, 0}});
        sc_box(e, L.lift[row], box, hoistm[row], 0, 0.8f, 0, 1.0f, 0.12f, 0.3f);
        sc_box(e, L.lift[row], box, steel, -0.45f, 0.8f, 0, 0.04f, 2.0f, 0.04f);
        sc_box(e, L.lift[row], box, steel, 0.45f, 0.8f, 0, 0.04f, 2.0f, 0.04f);
        sc_box(e, L.lift[row], box, sc_mat(e, row ? 0xbc9bff : 0x88dda9, 0, 0.5f), 0, 0, 0, 0.9f, 0.7f, 0.7f);
    }
    L.shuttle = br_node_make(e, &(br_nodedesc){.parent = root, .position = {28, 0, 0}});
    sc_box(e, L.shuttle, box, hoistm[0], 0, 0, 0, 1.4f, 0.4f, 2.2f);
    // walkway lines (a line mesh) and flow arrows
    br_v3 lp[80];
    uint32_t lc[80];
    for (int i = 0; i < 40; i++) {
        lp[2 * i] = (br_v3){-28 + i * 1.4f, 0.01f, 0};
        lp[2 * i + 1] = (br_v3){-28 + i * 1.4f + 0.8f, 0.01f, 0};
        lc[2 * i] = lc[2 * i + 1] = 0xff30d0ffu;
    }
    br_mesh lines = br_mesh_make(e, &(br_meshdata){.positions = lp, .colors = lc, .nvertices = 80, .flags = BR_MESH_LINES});
    br_matdesc ld = br_mat_defaults();
    ld.line_width = 3;
    br_node_make(e, &(br_nodedesc){.parent = root, .mesh = lines, .mat = br_mat_make(e, &ld)});
    br_light_make(e, &(br_lightdesc){.kind = BR_SUN, .direction = {-0.35f, -1, -0.45f}, .intensity = 2.6f, .shadows = 1});
    br_env_set(e, &(br_envdesc){.kind = BR_ENV_SKY, .zenith = {0.32f, 0.36f, 0.42f}, .horizon = {0.5f, 0.52f, 0.55f}, .ground = {0.2f, 0.2f, 0.2f}});
    return L;
}

// The motions a PLC poller would state, at time t (each hoist a move).
static inline void scene_line_move(br_engine *e, sc_line_t *L, double t, int k)
{
    for (int r = 0; r < 2; r++) {
        float from = -20.0f + r * 10 + (float)((k + r) % 4) * 5.4f;
        float to = from + ((k % 2) ? -5.4f : 5.4f);
        br_move(e, L->hoist[r], BR_POS, &(br_motion){.kind = BR_RATE, .start = t, .from = {from, 0, r ? -3.3f : 3.3f, 0},
                                                      .rate = {to > from ? 1.2f : -1.2f, 0, 0}, .limited = 1,
                                                      .lo = {fminf(from, to), -1, -10, 0}, .hi = {fmaxf(from, to), 1, 10, 0},
                                                      .soft = 0.3f, .blend = 0.25f});
        br_move(e, L->lift[r], BR_POS, &(br_motion){.kind = BR_TWEEN, .start = t, .to = {0, (k % 2) ? 0.6f : 2.5f, 0, 0},
                                                     .duration = 2.5f, .ease = BR_EASE_INOUT, .blend = 0.2f});
    }
    br_move(e, L->shuttle, BR_POS, &(br_motion){.kind = BR_TWEEN, .start = t, .to = {28, 0, (k % 2) ? 3.3f : -3.3f, 0}, .duration = 3, .ease = BR_EASE_INOUT});
}

// A CAD-like assembly: a frame of beams, plates with bolt patterns,
// pipes, flanges. n parts total.
static inline br_node scene_cad(br_engine *e, int n, br_node *outlined)
{
    // tessellated as CAD exports are: coarse for small parts
    br_mesh bolt = br_cylinder(e, 0.02f, 0.06f, 12);
    br_mesh nut = br_cylinder(e, 0.035f, 0.03f, 6);
    br_mesh plate = br_box(e, (br_v3){1, 1, 1});
    br_mesh pipe = br_cylinder(e, 0.08f, 1, 32);
    br_mesh flange = br_torus(e, 0.1f, 0.025f, 32);
    br_mesh ball = br_sphere(e, 0.06f, 20);
    br_mat mats[6] = {sc_mat(e, 0xb8bec6, 1, 0.3f), sc_mat(e, 0x2f6fb0, 0, 0.45f), sc_mat(e, 0xd0d4d8, 0, 0.55f),
                      sc_mat(e, 0xc7a14a, 1, 0.25f), sc_mat(e, 0x3c3f44, 0, 0.7f), sc_mat(e, 0xd94f30, 0, 0.4f)};
    br_node root = br_node_make(e, 0);
    int made = 0, side = 1;
    while (side * side * side * 12 < n) side++;
    for (int i = 0; made < n; i++) {
        float x = (float)(i % side) * 1.2f, y = (float)((i / side) % side) * 1.2f, z = (float)(i / (side * side)) * 1.2f;
        br_node cell = br_node_make(e, &(br_nodedesc){.parent = root, .position = {x, y, z}});
        br_node_make(e, &(br_nodedesc){.parent = cell, .mesh = plate, .mat = mats[1], .scale = {1, 0.04f, 1}});
        made++;
        for (int b = 0; b < 8 && made < n; b++, made += 2) {
            float bx = -0.4f + (float)(b % 4) * 0.266f, bz = b < 4 ? -0.42f : 0.42f;
            br_node_make(e, &(br_nodedesc){.parent = cell, .mesh = bolt, .mat = mats[0], .position = {bx, 0.02f, bz}});
            br_node_make(e, &(br_nodedesc){.parent = cell, .mesh = nut, .mat = mats[3], .position = {bx, 0.02f, bz}});
        }
        if (made < n) {
            br_node p = br_node_make(e, &(br_nodedesc){.parent = cell, .mesh = pipe, .mat = mats[2], .position = {0, 0.02f, 0}, .scale = {1, 0.6f, 1}});
            if (outlined && i == side / 2) *outlined = p;
            made++;
        }
        if (made < n) { br_node_make(e, &(br_nodedesc){.parent = cell, .mesh = flange, .mat = mats[5], .position = {0, 0.62f, 0}}); made++; }
        if (made < n) { br_node_make(e, &(br_nodedesc){.parent = cell, .mesh = ball, .mat = mats[4], .position = {0.3f, 0.08f, 0}}); made++; }
    }
    br_light_make(e, &(br_lightdesc){.kind = BR_SUN, .direction = {-0.5f, -1, -0.3f}, .intensity = 2.5f, .shadows = 1});
    br_env_set(e, &(br_envdesc){.kind = BR_ENV_SKY, .zenith = {0.5f, 0.52f, 0.56f}, .horizon = {0.62f, 0.62f, 0.62f}, .ground = {0.25f, 0.25f, 0.25f}});
    return root;
}

// A procedural texture: tiles with grout, in a color; and its normals.
static inline br_tex sc_tiles(br_engine *e, uint32_t rgb, int normals, int seed)
{
    static uint8_t px[256 * 256 * 4];
    sc_rng = (uint32_t)seed * 7919u + 1;
    float jitter[64];
    for (int i = 0; i < 64; i++) jitter[i] = sc_rand();
    for (int y = 0; y < 256; y++)
        for (int x = 0; x < 256; x++) {
            int tx = x % 64, ty = y % 64, t = (y / 64) * 4 + x / 64;
            float gx = fminf((float)tx, 63.0f - (float)tx), gy = fminf((float)ty, 63.0f - (float)ty);
            float g = fminf(gx, gy);
            uint8_t *o = px + (y * 256 + x) * 4;
            if (normals) {
                float nx = gx < 3 ? (tx < 32 ? -0.6f : 0.6f) : 0, ny = gy < 3 ? (ty < 32 ? -0.6f : 0.6f) : 0;
                if (gx < gy) ny = 0; else nx = 0;
                float l = sqrtf(nx * nx + ny * ny + 1);
                o[0] = (uint8_t)((nx / l * 0.5f + 0.5f) * 255);
                o[1] = (uint8_t)((ny / l * 0.5f + 0.5f) * 255);
                o[2] = (uint8_t)((1 / l * 0.5f + 0.5f) * 255);
                o[3] = 255;
            } else {
                float k = g < 3 ? 0.35f : 0.8f + 0.2f * jitter[t];
                o[0] = (uint8_t)(((rgb >> 16) & 255) * k);
                o[1] = (uint8_t)(((rgb >> 8) & 255) * k);
                o[2] = (uint8_t)((rgb & 255) * k);
                o[3] = 255;
            }
        }
    return br_tex_make(e, &(br_texdata){px, 256, 256, !normals});
}

typedef struct { br_light *lights; int nlights; } sc_game_t;

// A game-like yard: crates, pillars and spheres of many textured
// materials, lamps that wander (each a node with a light, moved by a
// wave), a sun casting shadows, fog.
static inline void scene_game(br_engine *e, int nobj, int nlights, int nmats)
{
    sc_rng = 99;
    br_mesh box = br_box(e, (br_v3){1, 1, 1}), sph = br_sphere(e, 0.5f, 32), cyl = br_cylinder(e, 0.4f, 3, 24);
    br_mesh lamp = br_sphere(e, 0.08f, 12);
    br_tex nrm = sc_tiles(e, 0, 1, 0);
    br_mat *mats = (br_mat *)malloc(sizeof(br_mat) * (size_t)nmats);
    for (int i = 0; i < nmats; i++) {
        br_matdesc d = br_mat_defaults();
        uint32_t rgb = (uint32_t)(sc_rand() * 0xffffff);
        d.color = br_rgb(0xffffff);
        d.color_tex = sc_tiles(e, rgb | 0x404040, 0, i);
        d.normal_tex = nrm;
        d.roughness = 0.2f + 0.7f * sc_rand();
        d.metallic = sc_rand() < 0.25f ? 1.0f : 0.0f;
        if (i % 7 == 0) d.flags |= BR_MAT_TRIPLANAR, d.tile = 2;
        mats[i] = br_mat_make(e, &d);
    }
    br_matdesc g = br_mat_defaults();
    g.color_tex = sc_tiles(e, 0x8a8278, 0, 1000);
    g.normal_tex = nrm;
    g.flags = BR_MAT_TRIPLANAR;
    g.tile = 4;
    g.roughness = 0.8f;
    br_node_make(e, &(br_nodedesc){.mesh = br_plane(e, 120, 120), .mat = br_mat_make(e, &g)});
    for (int i = 0; i < nobj; i++) {
        float x = (sc_rand() - 0.5f) * 100, z = (sc_rand() - 0.5f) * 100;
        int k = i % 3;
        br_mesh m = k == 0 ? box : k == 1 ? sph : cyl;
        float s = 0.6f + sc_rand() * 1.6f;
        br_node_make(e, &(br_nodedesc){.mesh = m, .mat = mats[i % nmats], .position = {x, k == 1 ? s / 2 : k == 0 ? s / 2 : 0, z},
                                        .rotation = br_axis_angle((br_v3){0, 1, 0}, sc_rand() * 6.28f), .scale = {s, s, s}});
    }
    br_matdesc lm = br_mat_defaults();
    lm.flags = BR_MAT_UNLIT;
    lm.color = br_rgb(0xffe0a0);
    lm.emissive = (br_v3){4, 3, 2};
    br_mat lampm = br_mat_make(e, &lm);
    for (int i = 0; i < nlights; i++) {
        float x = (sc_rand() - 0.5f) * 90, z = (sc_rand() - 0.5f) * 90;
        br_node n = br_node_make(e, &(br_nodedesc){.mesh = lamp, .mat = lampm, .position = {x, 1.2f, z}, .flags = BR_NO_SHADOW});
        br_v3 c = {0.5f + 0.5f * sc_rand(), 0.4f + 0.5f * sc_rand(), 0.3f + 0.6f * sc_rand()};
        br_light_make(e, &(br_lightdesc){.kind = BR_POINT, .parent = n, .color = c, .intensity = 6, .range = 7});
        br_move(e, n, BR_POS, &(br_motion){.kind = BR_WAVE, .from = {x, 1.2f, z, 0}, .amp = {2.5f * sc_rand(), 0.4f, 2.5f * sc_rand(), 0},
                                            .period = 3 + 4 * sc_rand()});
    }
    br_light_make(e, &(br_lightdesc){.kind = BR_SUN, .direction = {-0.6f, -0.5f, -0.4f}, .intensity = 1.2f, .shadows = 1,
                                     .color = {1, 0.85f, 0.7f}});
    br_env_set(e, &(br_envdesc){.kind = BR_ENV_SKY, .zenith = {0.12f, 0.16f, 0.3f}, .horizon = {0.45f, 0.38f, 0.33f}, .ground = {0.12f, 0.1f, 0.09f}});
    free(mats);
}

// Roughness across, metallic down: the standard material check.
static inline void scene_spheres(br_engine *e, uint32_t rgb)
{
    br_mesh s = br_sphere(e, 0.42f, 64);
    for (int m = 0; m < 2; m++)
        for (int r = 0; r < 7; r++)
            br_node_make(e, &(br_nodedesc){.mesh = s, .mat = sc_mat(e, rgb, (float)m, r ? (float)r / 6.0f : 0.01f), .position = {(float)r - 3, 0.5f - (float)m, 0}});
}

// examples/hello_cube.c's scene: an orange cube turning on a grey
// ground under the default sky, the sun casting its shadow.
static inline br_node scene_hello(br_engine *e)
{
    br_node cube = br_add(e, br_box(e, (br_v3){1, 1, 1}), br_paint(e, 0xe8853a, 0.4f, 0), (br_v3){0, 0.5f, 0});
    br_add(e, br_plane(e, 8, 8), br_paint(e, 0x9aa0a6, 0.8f, 0), (br_v3){0, 0, 0});
    br_spin(e, cube, (br_v3){0, 0.314f, 0});
    br_sun(e, (br_v3){-0.4f, -1, -0.3f});
    return cube;
}

// examples/shaders.c's scene: material code (toon shading with the sun's
// shadow, a pulsing alarm glow, stripes flowing along pipes).
static inline void scene_shaders(br_engine *e)
{
    static char const toon[] =
        "void br_surface(inout br_surf s)\n"
        "{\n"
        "    float l = max(dot(s.normal, br_sun_dir()), 0.0) * br_sun_shadow(s.world, s.normal);\n"
        "    float tone = l > 0.45 ? 1.0 : l > 0.05 ? 0.72 : 0.48;\n"
        "    float edge = 1.0 - smoothstep(0.2, 0.3, dot(s.normal, s.view));\n"
        "    s.color.rgb = mix(s.color.rgb * tone, vec3(0.03), edge);\n"
        "    s.unlit = true;\n"
        "}\n";
    static char const alarm[] =
        "void br_surface(inout br_surf s)\n"
        "{\n"
        "    float k = 0.5 - 0.5 * cos(6.2831853 * br_params[0].w * br_time());\n"
        "    s.emissive += br_params[0].rgb * k * k;\n"
        "}\n";
    static char const flow[] =
        "void br_surface(inout br_surf s)\n"
        "{\n"
        "    float f = s.uv.y * br_params[0].x + br_time() * br_params[0].y;\n"
        "    float w = fwidth(f) + 1e-4;\n"
        "    float x = fract(f);\n"
        "    float on = smoothstep(0.0, w, x) - smoothstep(0.35, 0.35 + w, x);\n"
        "    s.color.rgb = mix(s.color.rgb, br_params[1].rgb, on);\n"
        "    s.emissive += br_params[1].rgb * br_params[1].w * on;\n"
        "}\n";
    br_shader sh_toon = br_shader_make(e, BR_S(toon), BR_S("")), sh_alarm = br_shader_make(e, BR_S(alarm), BR_S(""));
    br_shader sh_flow = br_shader_make(e, BR_S(flow), BR_S(""));
    br_add(e, br_plane(e, 14, 10), br_paint(e, 0x9a9c9e, 0.85f, 0), (br_v3){0, 0, 0});
    br_mat red = br_mat_make(e, &(br_matdesc){.color = br_rgb(0xe0533d), .shader = sh_toon});
    br_mat teal = br_mat_make(e, &(br_matdesc){.color = br_rgb(0x2fa39a), .shader = sh_toon});
    br_add(e, br_sphere(e, 0.55f, 0), red, (br_v3){-3.4f, 0.55f, 0.6f});
    br_spin(e, br_add(e, br_torus(e, 0.45f, 0.15f, 0), teal, (br_v3){-2.2f, 0.75f, -0.3f}), (br_v3){0.6f, 0.9f, 0});
    br_add(e, br_cone(e, 0.4f, 1.0f, 0), teal, (br_v3){-3.3f, 0, -0.9f});
    br_mat steel = br_paint(e, 0xc2c6ca, 0.4f, 1);
    br_mat tripped = br_mat_make(e, &(br_matdesc){.color = br_rgb(0x6a2a24), .roughness = 0.5f, .shader = sh_alarm,
                                                  .params = {{1.6f, 0.1f, 0.05f, 2}}});
    br_node_make(e, &(br_nodedesc){.mesh = br_cylinder(e, 0.38f, 0.9f, 0), .mat = tripped, .position = {-0.45f, 0.68f, 0.4f},
                                    .rotation = br_axis_angle((br_v3){0, 0, 1}, 1.5707963f)});
    br_add(e, br_box(e, (br_v3){1.1f, 0.3f, 0.7f}), steel, (br_v3){-0.9f, 0.15f, 0.4f});
    br_mat water = br_mat_make(e, &(br_matdesc){.color = br_rgb(0x8f979e), .roughness = 0.35f, .metallic = 1, .shader = sh_flow,
                                                .params = {{9, 1.5f}, {0.10f, 0.45f, 1.0f, 0.6f}}});
    br_mat steam = br_mat_make(e, &(br_matdesc){.color = br_rgb(0x8f979e), .roughness = 0.35f, .metallic = 1, .shader = sh_flow,
                                                .params = {{9, -1.0f}, {1.0f, 0.75f, 0.2f, 0.4f}}});
    br_quat across = br_axis_angle((br_v3){0, 0, 1}, -1.5707963f);
    br_node_make(e, &(br_nodedesc){.mesh = br_cylinder(e, 0.12f, 2.4f, 0), .mat = water, .position = {0.6f, 0.4f, -0.6f}, .rotation = across});
    br_node_make(e, &(br_nodedesc){.mesh = br_cylinder(e, 0.12f, 2.4f, 0), .mat = steam, .position = {0.6f, 0.9f, -1.0f}, .rotation = across});
    br_add(e, br_cylinder(e, 0.6f, 1.5f, 0), br_paint(e, 0xe4e1da, 0.35f, 0), (br_v3){3.55f, 0, -0.8f});
    br_sun(e, (br_v3){-0.5f, -1, -0.6f});
}

// A studio for what the other scenes leave out: a picture environment (made
// here: a sky gradient with a bright patch for a sun), a spot light and a
// point light both casting shadows, textures, a line; drawn with 4x
// multisampling, a depth prepass, occlusion and bloom.
static inline void scene_studio(br_engine *e)
{
    static float img[128 * 64 * 3];
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 128; x++) {
            float *p = img + (y * 128 + x) * 3, t = (float)y / 63;
            int sun = (x - 40) * (x - 40) + (y - 18) * (y - 18) < 9;
            p[0] = sun ? 40 : y < 32 ? 0.25f + 0.5f * t : 0.35f;
            p[1] = sun ? 36 : y < 32 ? 0.45f + 0.4f * t : 0.28f;
            p[2] = sun ? 30 : y < 32 ? 0.9f : 0.2f;
        }
    br_env_set(e, &(br_envdesc){.kind = BR_ENV_IMAGE, .pixels = img, .width = 128, .height = 64, .intensity = 0.6f});
    br_matdesc fd = br_mat_defaults();
    fd.color_tex = sc_tiles(e, 0x9a948c, 0, 7);
    fd.normal_tex = sc_tiles(e, 0, 1, 0);
    fd.roughness = 0.7f;
    br_node_make(e, &(br_nodedesc){.mesh = br_plane(e, 16, 16), .mat = br_mat_make(e, &fd)});
    br_node_make(e, &(br_nodedesc){.mesh = br_box(e, (br_v3){1, 1, 1}), .mat = sc_mat(e, 0x3070c0, 0, 0.35f), .position = {-0.9f, 0.5f, 0},
                                    .rotation = br_axis_angle((br_v3){0, 1, 0}, 0.5f)});
    br_node_make(e, &(br_nodedesc){.mesh = br_sphere(e, 0.55f, 48), .mat = sc_mat(e, 0xd8d0c8, 1, 0.2f), .position = {0.8f, 0.55f, 0.3f}});
    br_node_make(e, &(br_nodedesc){.mesh = br_torus(e, 0.45f, 0.12f, 48), .mat = sc_mat(e, 0xc03030, 0, 0.5f), .position = {0.2f, 0.12f, 1.4f}});
    br_light_make(e, &(br_lightdesc){.kind = BR_SPOT, .position = {2.5f, 4, 2}, .direction = {-0.5f, -1, -0.4f}, .intensity = 60,
                                     .range = 12, .outer = 0.6f, .inner = 0.4f, .shadows = 1, .color = {1, 0.9f, 0.75f}});
    br_light_make(e, &(br_lightdesc){.kind = BR_POINT, .position = {-2.2f, 1.6f, 1.2f}, .intensity = 12, .range = 8, .shadows = 1,
                                     .color = {0.5f, 0.7f, 1}});
    br_v3 pts[2] = {{-2.5f, 0.01f, -1.5f}, {2.5f, 0.01f, -1.5f}};
    uint32_t idx[2] = {0, 1};
    br_mesh line = br_mesh_make(e, &(br_meshdata){.positions = pts, .nvertices = 2, .indices = idx, .nindices = 2, .flags = BR_MESH_LINES});
    br_matdesc ld = br_mat_defaults();
    ld.color = br_rgb(0xffd040);
    ld.line_width = 3;
    br_node_make(e, &(br_nodedesc){.mesh = line, .mat = br_mat_make(e, &ld)});
}
