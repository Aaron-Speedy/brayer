// plot.c: data visualization. Left, a surface plot with a color map
// (vertex colors) and axes drawn as lines; right, a bar chart of live
// data: every few seconds new values arrive, and each bar is told once to
// tween to its new height and color. Brayer animates between updates and
// draws nothing when the data stops changing.
#include "common/app.h"

enum { PLOT_NX = 12, PLOT_NZ = 8, CMD_ORTHO = 1, CMD_PAUSE };

typedef struct {
    br_node bar[PLOT_NX * PLOT_NZ], box[PLOT_NX * PLOT_NZ];   // scaled, and tinted
    double next;
    int ortho, paused;
    uint32_t seed;
} plot;

// A perceptual color map (viridis, five stops) as sRGB bytes.
static uint32_t plot_color(float t)
{
    static float const c[5][3] = {{68, 1, 84}, {59, 82, 139}, {33, 145, 140}, {94, 201, 98}, {253, 231, 37}};
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    float x = t * 4;
    int i = x >= 4 ? 3 : (int)x;
    float f = x - i;
    uint32_t r = (uint32_t)(c[i][0] + (c[i + 1][0] - c[i][0]) * f), g = (uint32_t)(c[i][1] + (c[i + 1][1] - c[i][1]) * f),
             b = (uint32_t)(c[i][2] + (c[i + 1][2] - c[i][2]) * f);
    return 0xff000000u | b << 16 | g << 8 | r;   // 0xAABBGGRR
}

// The same color, linear, for a tint (br_rgb takes 0xRRGGBB).
static br_v4 plot_rgb(float t)
{
    uint32_t c = plot_color(t);
    return br_rgb((c & 0xff) << 16 | (c & 0xff00) | (c >> 16 & 0xff));
}

static float plot_surface_f(float x, float z)
{
    float r = sqrtf(x * x + z * z);
    return 0.9f * expf(-r * r * 0.18f) * cosf(r * 2.2f) + 0.25f * sinf(x * 1.3f) * cosf(z * 1.1f);
}

static void plot_surface(app *a)
{
    br_engine *e = a->e;
    enum { N = 96 };
    static br_v3 pos[N * N];
    static uint32_t col[N * N], idx[(N - 1) * (N - 1) * 6];
    for (int j = 0; j < N; j++)
        for (int i = 0; i < N; i++) {
            float x = -3 + 6.0f * i / (N - 1), z = -3 + 6.0f * j / (N - 1), y = plot_surface_f(x, z);
            pos[j * N + i] = (br_v3){x, y + 1.2f, z};
            col[j * N + i] = plot_color((y + 0.7f) / 1.7f);
        }
    int k = 0;
    for (int j = 0; j < N - 1; j++)
        for (int i = 0; i < N - 1; i++) {
            uint32_t q = (uint32_t)(j * N + i);
            idx[k++] = q; idx[k++] = q + N; idx[k++] = q + 1;
            idx[k++] = q + 1; idx[k++] = q + N; idx[k++] = q + N + 1;
        }
    br_mesh m = br_mesh_make(e, &(br_meshdata){.positions = pos, .colors = col, .nvertices = N * N, .indices = idx, .nindices = k});
    br_mat surf = br_mat_make(e, &(br_matdesc){.roughness = 0.6f, .flags = BR_MAT_DOUBLE_SIDED});
    br_node_make(e, &(br_nodedesc){.mesh = m, .mat = surf, .position = {-4.5f, 0, 0}});
    // axes and a floor grid as line segments
    static br_v3 lp[200];
    int n = 0;
    for (int i = 0; i <= 6; i++) {
        float v = -3 + i;
        lp[n++] = (br_v3){v, 0.001f, -3}; lp[n++] = (br_v3){v, 0.001f, 3};
        lp[n++] = (br_v3){-3, 0.001f, v}; lp[n++] = (br_v3){3, 0.001f, v};
    }
    lp[n++] = (br_v3){-3, 0, -3}; lp[n++] = (br_v3){-3, 3, -3};
    br_mesh lines = br_mesh_make(e, &(br_meshdata){.positions = lp, .nvertices = n, .flags = BR_MESH_LINES});
    br_mat lm = br_mat_make(e, &(br_matdesc){.color = br_rgb(0x9aa3ad), .line_width = 1.5f, .flags = BR_MAT_UNLIT});
    br_node_make(e, &(br_nodedesc){.mesh = lines, .mat = lm, .position = {-4.5f, 0, 0}});
    br_node_make(e, &(br_nodedesc){.mesh = lines, .mat = lm, .position = {4.0f, 0, 0}});
}

static float plot_value(plot *p, int i, int j)
{
    p->seed = p->seed * 1664525u + 1013904223u;
    float noise = (float)(p->seed >> 8) / 16777216.0f;
    float base = 0.5f + 0.4f * sinf(i * 0.6f + (float)p->next * 0.3f) * cosf(j * 0.7f - (float)p->next * 0.2f);
    return 0.15f + 2.6f * fminf(fmaxf(base + 0.25f * (noise - 0.5f), 0.02f), 1.0f);
}

static void plot_update(app *a, plot *p)
{
    for (int j = 0; j < PLOT_NZ; j++)
        for (int i = 0; i < PLOT_NX; i++) {
            float h = plot_value(p, i, j);
            br_node b = p->bar[j * PLOT_NX + i];
            br_move(a->e, b, BR_SCALE, &(br_motion){.kind = BR_TWEEN, .start = a->now, .to = {1, h, 1, 0}, .duration = 1.2f,
                                                     .ease = BR_EASE_INOUT});
            br_move(a->e, p->box[j * PLOT_NX + i], BR_TINT, &(br_motion){.kind = BR_TWEEN, .start = a->now, .to = plot_rgb(h / 2.8f),
                                                    .duration = 1.2f, .ease = BR_EASE_INOUT});
        }
}

static void plot_init(app *a)
{
    br_engine *e = a->e;
    plot *p = a->state = calloc(1, sizeof *p);
    p->seed = 7;
    br_env_set(e, &(br_envdesc){.kind = BR_ENV_SKY, .zenith = {0.05f, 0.06f, 0.08f}, .horizon = {0.12f, 0.13f, 0.15f},
                                .ground = {0.04f, 0.04f, 0.05f}, .intensity = 2});
    br_light_make(e, &(br_lightdesc){.kind = BR_SUN, .direction = {-0.3f, -1, -0.6f}, .intensity = 2.5f, .shadows = 1});
    plot_surface(a);
    // the bars: a unit box standing on y = 0, scaled in y by the data
    br_mesh unit = br_box(e, (br_v3){0.4f, 1, 0.4f});
    br_mat white = br_mat_make(e, &(br_matdesc){.roughness = 0.4f});
    for (int j = 0; j < PLOT_NZ; j++)
        for (int i = 0; i < PLOT_NX; i++) {
            br_node base = br_node_make(e, &(br_nodedesc){.position = {4.0f - 2.75f + i * 0.5f, 0, -1.75f + j * 0.5f}});
            // a child box lifted half its height, so scaling grows it upward
            br_node b = br_node_make(e, &(br_nodedesc){.parent = base, .scale = {1, 0.1f, 1}});
            p->box[j * PLOT_NX + i] = br_node_make(e, &(br_nodedesc){.parent = b, .mesh = unit, .mat = white, .position = {0, 0.5f, 0}});
            p->bar[j * PLOT_NX + i] = b;
        }
    p->next = 0;
    plot_update(a, p);
    a->vd = (br_viewdesc){.features = BR_SHADOWS | BR_AO | BR_SKY | BR_REFINE, .ao_radius = 0.4f,
                          .background = {0.05f, 0.06f, 0.08f, 1}};
    br_view_set_camera(e, a->view, &(br_camera){.position = {0.2f, 9.5f, 15.5f}, .target = {-0.2f, 0.8f, 0}, .fov = 0.6f}, 0);
}

static void plot_frame(app *a, double now)
{
    plot *p = a->state;
    if (!p->paused && now >= p->next + 3) {
        p->next = now;
        plot_update(a, p);
    }
}

static void plot_labels(app *a)
{
    plot *p = a->state;
    br_v4 c = {0.6f, 0.7f, 0.8f, 1};
    app_label(a, (br_v3){-4.5f, 3.6f, -3}, "f(x, z) = e^(-r^2/5.5) cos 2.2r + ...", c);
    app_label(a, (br_v3){4.0f, 3.6f, -3}, p->paused ? "Throughput by cell (paused)" : "Throughput by cell, live", c);
    char s[32];
    for (int i = 0; i <= 3; i++) {
        snprintf(s, sizeof s, "%d", i * 100);
        app_label(a, (br_v3){4.0f - 3, (float)i, -3}, s, (br_v4){0.4f, 0.45f, 0.5f, 1});
    }
}

static void plot_command(app *a, int id)
{
    plot *p = a->state;
    if (id == CMD_ORTHO) {
        p->ortho = !p->ortho;
        br_camera c = br_view_get_camera(a->e, a->view);
        c.ortho = p->ortho ? 9 : 0;
        br_view_set_camera(a->e, a->view, &c, 0);
    }
    if (id == CMD_PAUSE) {
        p->paused = !p->paused;
        br_touch(a->e);
    }
}

static demo const demo_plot = {
    .name = "plot", .title = "Data visualization",
    .blurb = "A color-mapped surface plot and a live 3D bar chart whose bars tween to new data",
    .init = plot_init, .frame = plot_frame, .labels = plot_labels, .command = plot_command,
    .commands = {{"Projection: orthographic or perspective", CMD_ORTHO}, {"Live data: pause or resume", CMD_PAUSE}},
};

#ifndef BR_LAUNCHER
int main(int argc, char **argv)
{
    demo const *d[] = {&demo_plot};
    return app_main(d, 1, argc, argv);
}
#endif
