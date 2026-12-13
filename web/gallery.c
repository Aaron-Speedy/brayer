// gallery.c: the web gallery (web/index.html): five scenes drawn by brayer
// in the browser, each stating its motion once and leaving the animating
// to brayer.
//
//   pump station  an HMI: two tanks whose levels move while a pump runs,
//                 pumps with turning fans, pipes whose stripes show the
//                 flow, a tripped pump pulsing red; tap a pump to start or
//                 stop it, tap anything to see what it is
//   materials     metals and paints, rough to polished, in a studio of
//                 soft boxes (a picture environment made here)
//   valve         a glTF model fetched by the page; its picture decoded by
//                 the browser and filled in when it arrives; its wheel
//                 turned by the model's own animation
//   material code toon shading, an alarm glow, flow along pipes
//   assembly      3,000 CAD parts (multi-draw, picking, an outline)
//
// The page owns the loop, the canvas, input, quality and labels
// (web/gallery.js); this file owns the scenes. Exports are g_*; the one
// import of its own is gallery_image (a picture for the page to decode).
#ifdef __wasm__
#  define BRAYER_WEB
#  define EXPORT(name) __attribute__((export_name(#name)))
#else
#  define EXPORT(name)
#endif
#define BRAYER_IMPLEMENTATION
#include "../brayer.h"
#include "../tests/scenes.h"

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
void br_log(char const *s, int32_t n);                  // the page's console
int32_t gallery_image(void const *bytes, int32_t n);    // a picture to decode: its job number

static void *grow(void *ctx, ptrdiff_t *size) { (void)ctx; return malloc((size_t)*size); }
static void diag(void *ctx, br_diag const *d) { (void)ctx; br_log(d->msg.data, (int32_t)d->msg.len); }

enum { G_PLANT, G_MATERIALS, G_VALVE, G_SHADERS, G_CAD, G_N };
enum { TIER_LOW, TIER_MEDIUM, TIER_HIGH };

static br_arena arena;
static br_engine *e;
static br_view v;
static br_viewdesc vd;
static int scene, tier;
static double now;

// ---- quality: what each tier turns on --------------------------------

static void tier_set(void)
{
    uint32_t base = vd.features & (BR_SKY | BR_FOG | BR_OUTLINE | BR_GRID);
    vd.features = base | BR_SHADOWS;
    if (tier >= TIER_MEDIUM) vd.features |= BR_AO | BR_BLOOM;
    if (tier >= TIER_HIGH) vd.features |= BR_REFINE;
    vd.msaa = tier == TIER_HIGH ? 4 : 2;
    vd.shadow_size = tier == TIER_HIGH ? 2048 : 1024;
    vd.cascades = tier == TIER_HIGH ? 3 : tier == TIER_MEDIUM ? 2 : 1;
}

// ---- the pump station --------------------------------------------------

enum { U_NONE, U_T1, U_T2, U_P1, U_P2, U_PIPE, U_VALVE, U_FLOOR, U_N };
static struct {
    br_node level[2], fan[2], pump[2];
    br_mat flow;        // the pipes' material: stripes move while P1 runs
    int running;
    float l0, l1;       // levels (0..1) when P1 last started or stopped
    double since;
} P;
static float const tank_h = 2.6f, tank_r = 0.9f, flow_rate = 0.04f;   // level a second

static br_mat mat(uint32_t rgb, float rough, float metal) { return br_paint(e, rgb, rough, metal); }

static br_node part(br_mesh m, br_mat mt, br_v3 at, br_quat q, br_v3 s, uint32_t user)
{
    if (q.w == 0 && q.x == 0 && q.y == 0 && q.z == 0) q.w = 1;
    return br_node_make(e, &(br_nodedesc){.mesh = m, .mat = mt, .position = at, .rotation = q, .scale = s, .user = user});
}

static br_quat const along_x = {0, 0, -0.70710678f, 0.70710678f};   // a cylinder's +y turned to +x

// a level, filling (or emptying) from what it shows now toward full or
// empty at flow_rate: stated once, when the pump starts or stops
static float level_now(int k)
{
    float l = k ? P.l1 : P.l0;
    if (!P.running) return l;
    float d = (float)(now - P.since) * flow_rate;
    return k ? fminf(l + d, 0.95f) : fmaxf(l - d, 0.05f);
}

static void levels_state(void)
{
    for (int k = 0; k < 2; k++) {
        float l = level_now(k), to = k ? 0.95f : 0.05f;
        float s = l * tank_h;
        if (!P.running) {
            br_move(e, P.level[k], BR_SCALE, &(br_motion){.kind = BR_HOLD, .to = {1, s, 1, 0}});
            continue;
        }
        float secs = (to > l ? to - l : l - to) / flow_rate;
        br_move(e, P.level[k], BR_SCALE, &(br_motion){.kind = BR_TWEEN, .start = now, .to = {1, to * tank_h, 1, 0},
                                                      .duration = secs > 0.01f ? secs : 0.01f, .ease = BR_EASE_LINEAR});
    }
}

static void pump_set(int run)
{
    P.l0 = level_now(0);
    P.l1 = level_now(1);
    P.since = now;
    P.running = run;
    levels_state();
    if (run) br_spin(e, P.fan[0], (br_v3){25, 0, 0});
    else br_move(e, P.fan[0], BR_ROT, &(br_motion){.kind = BR_RATE, .rate = {0, 0, 0, 0}, .blend = 1.5f});   // spins down
    br_matdesc d = br_mat_get(e, P.flow);
    d.params[0].y = run ? 1.2f : 0;
    d.params[1].w = run ? 0.7f : 0.1f;
    br_mat_set(e, P.flow, &d);
}

static void plant_scene(void)
{
    static char const flow[] =
        "void br_surface(inout br_surf s)\n"
        "{\n"
        "    float f = s.uv.y * br_params[0].x - br_time() * br_params[0].y;\n"
        "    float w = fwidth(f) + 1e-4, x = fract(f);\n"
        "    float on = smoothstep(0.0, w, x) - smoothstep(0.3, 0.3 + w, x);\n"
        "    s.color.rgb = mix(s.color.rgb, br_params[1].rgb, on);\n"
        "    s.emissive += br_params[1].rgb * br_params[1].w * on;\n"
        "}\n";
    static char const alarm[] =
        "void br_surface(inout br_surf s)\n"
        "{\n"
        "    float k = 0.5 - 0.5 * cos(6.2831853 * br_params[0].w * br_time());\n"
        "    s.emissive += br_params[0].rgb * k * k;\n"
        "}\n";
    br_shader sh_flow = br_shader_make(e, BR_S(flow), BR_S("")), sh_alarm = br_shader_make(e, BR_S(alarm), BR_S(""));
    br_matdesc fd = br_mat_defaults();
    fd.color_tex = sc_tiles(e, 0x8d8a84, 0, 3);
    fd.normal_tex = sc_tiles(e, 0, 1, 0);
    fd.roughness = 0.75f;
    fd.tile = 6;
    br_node_make(e, &(br_nodedesc){.mesh = br_plane(e, 22, 14), .mat = br_mat_make(e, &fd), .user = U_FLOOR});
    br_mat shell = br_mat_make(e, &(br_matdesc){.color = {0.75f, 0.85f, 0.95f, 0.22f}, .roughness = 0.08f, .alpha = BR_BLEND});
    br_mat water = br_mat_make(e, &(br_matdesc){.color = br_rgb(0x2a7fd4), .roughness = 0.15f, .emissive = {0.01f, 0.04f, 0.09f}});
    br_mat steel = mat(0xb9bec4, 0.3f, 1), dark = mat(0x34383d, 0.6f, 0), blue = mat(0x2d5f9a, 0.4f, 0);
    br_mat green = mat(0x3f8a4a, 0.4f, 0), yellow = mat(0xe8b923, 0.5f, 0);
    br_mesh tank = br_cylinder(e, tank_r, tank_h, 64), unit = br_cylinder(e, tank_r - 0.04f, 1, 64);
    br_mesh ring = br_torus(e, tank_r + 0.02f, 0.035f, 64), cap = br_sphere(e, tank_r + 0.01f, 48);
    float tx[2] = {-4.2f, 4.2f};
    for (int k = 0; k < 2; k++) {
        part(tank, shell, (br_v3){tx[k], 0.25f, 0}, (br_quat){0}, (br_v3){1, 1, 1}, U_T1 + k);
        P.level[k] = part(unit, water, (br_v3){tx[k], 0.27f, 0}, (br_quat){0}, (br_v3){1, 0.5f * tank_h, 1}, U_T1 + k);
        for (int r = 0; r < 3; r++) part(ring, steel, (br_v3){tx[k], 0.25f + tank_h * (float)r / 2, 0}, (br_quat){0}, (br_v3){1, 1, 1}, U_T1 + k);
        part(cap, steel, (br_v3){tx[k], 0.25f + tank_h, 0}, (br_quat){0}, (br_v3){1, 0.25f, 1}, U_T1 + k);
        part(br_cylinder(e, tank_r + 0.1f, 0.25f, 48), dark, (br_v3){tx[k], 0, 0}, (br_quat){0}, (br_v3){1, 1, 1}, U_T1 + k);
    }
    // two pumps on skids: motor, fan cowl and fan, coupling, volute
    br_mesh skid = br_box(e, (br_v3){2.2f, 0.18f, 0.9f}), motor = br_cylinder(e, 0.32f, 1.0f, 48);
    br_mesh fanm = br_box(e, (br_v3){0.04f, 0.5f, 0.08f}), volute = br_sphere(e, 0.38f, 40), stub = br_cylinder(e, 0.14f, 0.5f, 32);
    for (int k = 0; k < 2; k++) {
        float z = k ? -2.4f : 2.0f;
        uint32_t u = U_P1 + k;
        br_mat body = k ? br_mat_make(e, &(br_matdesc){.color = br_rgb(0x6a2a24), .roughness = 0.45f, .shader = sh_alarm,
                                                      .params = {{1.8f, 0.12f, 0.05f, 1.5f}}})
                        : green;
        part(skid, dark, (br_v3){0, 0.09f, z}, (br_quat){0}, (br_v3){1, 1, 1}, u);
        P.pump[k] = part(motor, body, (br_v3){-0.85f, 0.55f, z}, along_x, (br_v3){1, 1, 1}, u);
        part(br_cylinder(e, 0.3f, 0.12f, 48), steel, (br_v3){-0.97f, 0.55f, z}, along_x, (br_v3){1, 1, 1}, u);
        P.fan[k] = br_node_make(e, &(br_nodedesc){.position = {-1.02f, 0.55f, z}, .user = u});
        for (int b = 0; b < 3; b++)
            br_node_make(e, &(br_nodedesc){.parent = P.fan[k], .mesh = fanm, .mat = yellow, .user = u,
                                            .rotation = br_axis_angle((br_v3){1, 0, 0}, (float)b * 1.0471976f)});
        part(br_cylinder(e, 0.12f, 0.3f, 24), steel, (br_v3){0.15f, 0.55f, z}, along_x, (br_v3){1, 1, 1}, u);
        part(volute, blue, (br_v3){0.75f, 0.55f, z}, (br_quat){0}, (br_v3){1, 1, 0.7f}, u);
        part(stub, blue, (br_v3){0.75f, 0.75f, z}, (br_quat){0}, (br_v3){1, 1, 1}, u);
    }
    if (P.fan[1].id) br_node_set_flags(e, P.pump[1], BR_OUTLINE2);
    // the pipes, T1's foot to P1's suction, P1 over to T2's top; stripes flow
    P.flow = br_mat_make(e, &(br_matdesc){.color = br_rgb(0x9aa1a8), .roughness = 0.3f, .metallic = 1, .shader = sh_flow,
                                          .params = {{6, 0, 0, 0}, {0.15f, 0.55f, 1.0f, 0.1f}}});
    br_mesh pipe = br_cylinder(e, 0.11f, 1, 24), elbow = br_sphere(e, 0.13f, 24);
    struct { br_v3 a, b; } const run[] = {
        {{-3.25f, 0.55f, 0}, {-1.6f, 0.55f, 0}}, {{-1.6f, 0.55f, 0}, {-1.6f, 0.55f, 2.0f}}, {{-1.6f, 0.55f, 2.0f}, {-1.3f, 0.55f, 2.0f}},
        {{0.75f, 1.0f, 2.0f}, {0.75f, 3.25f, 2.0f}}, {{0.75f, 3.25f, 2.0f}, {0.75f, 3.25f, 0}}, {{0.75f, 3.25f, 0}, {4.2f, 3.25f, 0}},
        {{4.2f, 3.25f, 0}, {4.2f, 2.9f, 0}},
    };
    for (int i = 0; i < (int)(sizeof run / sizeof run[0]); i++) {
        br_v3 a = run[i].a, b = run[i].b, d = {b.x - a.x, b.y - a.y, b.z - a.z};
        float len = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
        br_v3 dir = {d.x / len, d.y / len, d.z / len};
        // the cylinder's +y onto dir (uv.y runs along it: the flow's way)
        br_v3 ax = {dir.z, 0, -dir.x};
        float al = sqrtf(ax.x * ax.x + ax.z * ax.z);
        br_quat q = al < 1e-4f ? (dir.y > 0 ? (br_quat){0, 0, 0, 1} : br_axis_angle((br_v3){1, 0, 0}, 3.14159265f))
                               : br_axis_angle((br_v3){ax.x / al, 0, ax.z / al}, acosf(dir.y));
        part(pipe, P.flow, a, q, (br_v3){1, len, 1}, U_PIPE);
        part(elbow, steel, b, (br_quat){0}, (br_v3){1, 1, 1}, U_PIPE);
    }
    br_light_make(e, &(br_lightdesc){.kind = BR_SUN, .direction = {-0.45f, -1, -0.55f}, .intensity = 3, .shadows = 1});
    br_light_make(e, &(br_lightdesc){.kind = BR_POINT, .position = {0, 3.2f, -2.4f}, .color = {1, 0.25f, 0.1f}, .intensity = 6,
                                     .range = 5});
    P.l0 = 0.8f;
    P.l1 = 0.25f;
    P.running = 0;
    levels_state();
    pump_set(1);
    vd.features = BR_SKY | BR_OUTLINE;
    vd.outline_colors[1] = (br_v4){1, 0.2f, 0.1f, 1};
    vd.outline_colors[0] = (br_v4){1, 0.85f, 0.2f, 1};
    br_view_set_camera(e, v, &(br_camera){.position = {5.5f, 5.2f, 9.5f}, .target = {0, 1.2f, 0}, .fov = 0.8f}, 0);
}

// ---- materials ----------------------------------------------------------

// A studio made here: a dark room, a large soft box above and two strips
// at the sides, a warm one low behind (an equirectangular picture, linear)
static void studio_env(float intensity)
{
    enum { EW = 512, EH = 256 };
    static float img[EW * EH * 3];
    for (int y = 0; y < EH; y++)
        for (int x = 0; x < EW; x++) {
            float u = ((float)x + 0.5f) / EW, t = ((float)y + 0.5f) / EH;   // t: 0 up, 1 down
            float *p = img + (y * EW + x) * 3;
            float g = t < 0.5f ? 0.05f + 0.06f * t : 0.03f + 0.02f * (1 - t);
            p[0] = g; p[1] = g * 1.02f; p[2] = g * 1.08f;
            float box = (t < 0.18f && fabsf(u - 0.5f) < 0.18f) ? 9 : 0;                        // above
            float strip = (t > 0.30f && t < 0.52f && (fabsf(u - 0.25f) < 0.025f || fabsf(u - 0.75f) < 0.025f)) ? 14 : 0;
            float warm = (t > 0.42f && t < 0.5f && fabsf(u - 0.02f) < 0.06f) ? 6 : 0;
            p[0] += box + strip + warm * 1.0f;
            p[1] += box + strip + warm * 0.7f;
            p[2] += box + strip + warm * 0.4f;
        }
    br_env_set(e, &(br_envdesc){.kind = BR_ENV_IMAGE, .pixels = img, .width = EW, .height = EH, .intensity = intensity});
}

static void materials_scene(void)
{
    studio_env(0.8f);
    br_node_make(e, &(br_nodedesc){.mesh = br_plane(e, 30, 30), .mat = mat(0x1d1f22, 0.32f, 0)});
    br_mesh ball = br_sphere(e, 0.42f, 64);
    uint32_t const paint[6] = {0xb83a2e, 0xd88a2a, 0xe8e2d4, 0x2f7d6d, 0x2c4f9e, 0x151515};
    uint32_t const metal[6] = {0xf5d07a, 0xe9a27c, 0xd6d8da, 0xc0c4c8, 0xfaf8f2, 0x9a9da2};   // gold, copper, steel, ...
    for (int i = 0; i < 6; i++) {
        float x = -2.75f + 1.1f * (float)i, r = 0.06f + 0.17f * (float)i;
        part(ball, mat(paint[i], r, 0), (br_v3){x, 0.42f, 0.7f}, (br_quat){0}, (br_v3){1, 1, 1}, 1 + i);
        part(ball, mat(metal[i], r, 1), (br_v3){x, 0.42f, -0.6f}, (br_quat){0}, (br_v3){1, 1, 1}, 7 + i);
    }
    br_node knot = part(br_torus(e, 0.55f, 0.16f, 96), mat(0xe0c080, 0.15f, 1), (br_v3){0, 1.55f, -2.2f}, (br_quat){0},
                        (br_v3){1, 1, 1}, 13);
    br_spin(e, knot, (br_v3){0.35f, 0.5f, 0});
    br_light_make(e, &(br_lightdesc){.kind = BR_SPOT, .position = {1.5f, 6, 3}, .direction = {-0.25f, -1, -0.5f}, .intensity = 120,
                                     .range = 14, .outer = 0.7f, .inner = 0.25f, .shadows = 1, .color = {1, 0.95f, 0.88f}});
    vd.features = BR_SKY;
    vd.exposure = 1.1f;
    br_view_set_camera(e, v, &(br_camera){.position = {0.3f, 2.3f, 5.6f}, .target = {0, 0.55f, -0.3f}, .fov = 0.75f}, 0);
}

// ---- the valve (glTF) -----------------------------------------------------

static br_gltf model;
static br_tex jobs[64];
static int32_t job_last = -1;

// the page decodes pictures (createImageBitmap, off its main thread):
// a grey placeholder now, filled in by g_image when the pixels arrive
static int32_t decode_later(void *ctx, br_str bytes, br_arena *a, br_texdata *out)
{
    (void)ctx, (void)a;
    static uint8_t const grey[4 * 4] = {128, 128, 128, 255, 128, 128, 128, 255, 128, 128, 128, 255, 128, 128, 128, 255};
    job_last = gallery_image(bytes.data, (int32_t)bytes.len);
    *out = (br_texdata){.rgba = grey, .width = 2, .height = 2};
    return 1;
}
static void made(void *ctx, br_tex t)
{
    (void)ctx;
    if (job_last >= 0 && job_last < 64) jobs[job_last] = t;
}

static void valve_scene(void)
{
    studio_env(0.7f);
    br_light_make(e, &(br_lightdesc){.kind = BR_SUN, .direction = {-0.4f, -1, -0.7f}, .intensity = 2.2f, .shadows = 1});
    br_node_make(e, &(br_nodedesc){.mesh = br_cylinder(e, 2.2f, 0.06f, 96), .mat = mat(0x2a2c30, 0.45f, 0)});
    vd.features = BR_SKY;
    vd.exposure = 1.2f;
    br_view_set_camera(e, v, &(br_camera){.position = {2.0f, 1.9f, 2.8f}, .target = {0, 0.8f, 0}, .fov = 0.7f}, 0);
}

// ---- exports --------------------------------------------------------------

EXPORT(g_start) int32_t g_start(int32_t which, int32_t w, int32_t h, int32_t t)
{
    arena = (br_arena){.grow = grow};
    scene = which;
    tier = t;
    e = br_new(&arena, &(br_desc){.max_nodes = 20000, .vertex_bytes = 16 << 20, .index_bytes = 12 << 20},
               &(br_host){.glproc = br_webgl(), .diag = diag});
    if (!e) return 0;
    vd = (br_viewdesc){.width = w, .height = h, .to_framebuffer = 1};
    v = br_view_make(e, &vd);
    switch (which) {
    case G_PLANT: plant_scene(); break;
    case G_MATERIALS: materials_scene(); break;
    case G_VALVE: valve_scene(); break;
    case G_SHADERS:
        scene_shaders(e);
        vd.features = BR_SKY;
        br_view_set_camera(e, v, &(br_camera){.position = {0.1f, 2.4f, 5.0f}, .target = {0, 0.45f, -0.2f}}, 0);
        break;
    case G_CAD: {
        br_node sel = {0};
        scene_cad(e, 3000, &sel);
        br_node_set_flags(e, sel, BR_OUTLINE1);
        vd.features = BR_SKY | BR_OUTLINE;
        vd.outline_colors[0] = (br_v4){1, 0.75f, 0.1f, 1};
        br_view_set_camera(e, v, br_frame_box((br_camera){.position = {9, 7, 12}, .target = {3, 2, 3}}, (br_v3){0, 0, 0},
                                              (br_v3){8, 8, 8}, (float)w / (float)h), 0);
        break;
    }
    default: return 0;
    }
    tier_set();
    br_view_set(e, v, &vd);
    return e->gl != 0;
}

EXPORT(g_tier) void g_tier(int32_t t)
{
    tier = t;
    tier_set();
    br_view_set(e, v, &vd);
}

EXPORT(g_resize) void g_resize(int32_t w, int32_t h)
{
    vd.width = w;
    vd.height = h;
    br_view_set(e, v, &vd);
}

EXPORT(g_warm) int32_t g_warm(void) { return br_view_warm(e, v); }
EXPORT(g_wake) double g_wake(void) { return br_wake(e); }
EXPORT(g_frame) int32_t g_frame(double t)
{
    now = t;
    br_update(e, t);
    return br_draw(e, v);
}

// the camera turned by dx, dy radians and moved nearer by zoom
EXPORT(g_orbit) void g_orbit(float dx, float dy, float zoom)
{
    br_camera c = br_orbit(br_view_get_camera(e, v), dx, dy, zoom);
    br_view_set_camera(e, v, &c, 0);
}

EXPORT(g_lost) void g_lost(void) { br_gpu_lost(e); }
EXPORT(g_restore) int32_t g_restore(void) { return br_gpu_restore(e); }

// what is under pixel (x, y): its user value (0: nothing)
EXPORT(g_pick) int32_t g_pick(float x, float y)
{
    br_hit h;
    return br_pick(e, v, x, y, &h) ? (int32_t)h.user : 0;
}

// a tap on something: the pump station's P1 starts or stops
EXPORT(g_tap) void g_tap(int32_t user)
{
    if (scene == G_PLANT && user == U_P1) pump_set(!P.running);
}

// labels: for each labelled thing, where (x, y pixels; z: in front), and
// a value (a level, running); 4 floats each
static float labels[16 * 4];
EXPORT(g_labels) float *g_labels(void)
{
    int n = 0;
    if (scene == G_PLANT) {
        br_v3 at[4] = {{-4.2f, 3.4f, 0}, {4.2f, 3.4f, 0}, {-0.85f, 1.2f, 2.0f}, {-0.85f, 1.2f, -2.4f}};
        float val[4] = {br_shown(e, P.level[0], BR_SCALE).y / tank_h, br_shown(e, P.level[1], BR_SCALE).y / tank_h,
                        (float)P.running, -1};
        for (int i = 0; i < 4; i++, n++) {
            br_v3 p = br_project(e, v, at[i]);
            labels[n * 4] = p.x, labels[n * 4 + 1] = p.y, labels[n * 4 + 2] = p.z, labels[n * 4 + 3] = val[i];
        }
    }
    return labels;
}

// stats: calls, triangles, the frame's CPU time in brayer (ms), GPU bytes
static double stats[4];
EXPORT(g_stats) double *g_stats(void)
{
    br_stats s = br_view_stats(e, v);
    stats[0] = s.calls, stats[1] = (double)s.triangles, stats[2] = s.cpu_draw_ms + s.cpu_update_ms, stats[3] = (double)s.gpu_bytes;
    return stats;
}

// memory for the page to write into (a model's bytes, a picture's pixels)
EXPORT(g_buf) void *g_buf(int32_t n) { return malloc((size_t)n); }

// a glTF or GLB the page fetched; its pictures come later (g_image)
EXPORT(g_gltf) int32_t g_gltf(void const *bytes, int32_t n)
{
    br_arena scratch = {.grow = grow};
    br_gltfio io = {.decode = decode_later, .made = made};
    if (!br_gltf_load(e, &scratch, (br_str){(char const *)bytes, n}, &io, &model)) return 0;
    for (int32_t i = 0; i < model.nanims; i++) br_anim_play(e, model.anims[i], now, 1, 1);
    br_spin(e, model.root, (br_v3){0, 0.25f, 0});
    return 1;
}

// a decoded picture (RGBA, rows top first) for job k
EXPORT(g_image) void g_image(int32_t k, uint8_t const *rgba, int32_t w, int32_t h)
{
    if (k < 0 || k >= 64 || !jobs[k].id) return;
    br_tex_set(e, jobs[k], &(br_texdata){.rgba = rgba, .width = w, .height = h});
}
