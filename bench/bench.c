// Benchmarks: the three representative scenes, headless, at a given
// size. For each: scene build time, then frames with motion (CPU update,
// CPU draw, GPU time from timer queries, wall time per frame with the GPU
// waited for), then idle frames (nothing changes: what br_update and
// br_draw cost when there is nothing to do), memory.
//
//   bench [line|line-rich|cad|game|all] [width height] [frames]
//   bench readback [width height]   a turning cube shown through the CPU:
//                                   br_view_read against read_begin/end
#define BRAYER_IMPLEMENTATION
#define BRAYER_HOSTED
#include "../brayer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include "../tests/scenes.h"

static void diag(void *c, br_diag const *d) { (void)c; fprintf(stderr, "diag %d: %.*s\n", d->code, (int)d->msg.len, d->msg.data); }

static long rss_kb(void)
{
    FILE *f = fopen("/proc/self/statm", "r");
    long pages = 0, rss = 0;
    if (f) { if (fscanf(f, "%ld %ld", &pages, &rss) != 2) rss = 0; fclose(f); }
    return rss * 4;
}

static int cmpd(void const *a, void const *b) { double x = *(double const *)a, y = *(double const *)b; return x < y ? -1 : x > y; }

typedef struct { double mean, p50, p95, max; } stat_t;
static stat_t stats(double *v, int n)
{
    stat_t s = {0, 0, 0, 0};
    if (n <= 0) return s;
    for (int i = 0; i < n; i++) s.mean += v[i];
    s.mean /= n;
    qsort(v, (size_t)n, sizeof *v, cmpd);
    s.p50 = v[n / 2];
    s.p95 = v[(int)(n * 0.95)];
    s.max = v[n - 1];
    return s;
}

static void (*glfinish)(void);

static void run(char const *name, int w, int h, int frames)
{
    br_arena a = br_newarena(1 << 26);
    br_host host = {0};
    host.glproc = br_hostgl();
    host.diag = diag;
    host.workers = getenv("BR_THREADS") ? br_hostthreads(atoi(getenv("BR_THREADS"))) : 0;
    double t0 = br_hostclock(0);
    br_engine *e = br_new(&a, &(br_desc){.max_nodes = 120000, .max_meshes = 256, .max_materials = 512, .max_textures = 300, .max_lights = 300,
                                         .max_motions = 8192, .vertex_bytes = (int64_t)(getenv("BR_VBYTES") ? atoi(getenv("BR_VBYTES")) : 64) << 20, .index_bytes = (int64_t)(getenv("BR_VBYTES") ? atoi(getenv("BR_VBYTES")) : 64) << 20}, &host);
    br_clock_set(e, br_hostclock, 0);
    br_viewdesc vd = {.width = w, .height = h};
    br_camera cam = {0};
    sc_line_t L;
    int line = 0;
    if (!strncmp(name, "line", 4)) {
        line = 1;
        L = scene_line(e);
        scene_line_move(e, &L, 0, 0);
        vd.features = BR_SHADOWS | BR_GRID;   // the lean HMI view
        if (!strcmp(name, "line-rich")) vd.features |= BR_AO | BR_SKY | BR_OUTLINE | BR_REFINE | BR_BLOOM;
        cam = (br_camera){.position = {-14, 13, 18}, .target = {-4, 1, 0}, .fov = 0.8f};
    } else if (!strcmp(name, "cad")) {
        br_node sel = {0};
        scene_cad(e, 100000, &sel);
        br_node_set_flags(e, sel, BR_OUTLINE2);
        vd.features = BR_SHADOWS | BR_AO | BR_OUTLINE | BR_SKY | BR_REFINE;
        vd.min_pixels = getenv("BR_MINPX") ? (float)atof(getenv("BR_MINPX")) : 2;
        br_update(e, 0);
        cam = br_frame_box((br_camera){.position = {30, 20, 34}, .target = {7, 7, 7}}, (br_v3){0, 0, 0}, (br_v3){16, 16, 16}, (float)w / h);
    } else {
        scene_game(e, 2000, 256, 200);
        vd.features = BR_SHADOWS | BR_AO | BR_SKY | BR_BLOOM | BR_FOG | BR_PREPASS;
        vd.fog_density = 0.015f;
        vd.exposure = 1.4f;
        cam = (br_camera){.position = {0, 6, 22}, .target = {0, 0, 0}};
    }
    if (getenv("BR_FEATURES")) vd.features = (uint32_t)strtoul(getenv("BR_FEATURES"), 0, 0);
    if (getenv("BR_MSAA")) vd.msaa = atoi(getenv("BR_MSAA"));
    br_view v = br_view_make(e, &vd);
    br_view_set_camera(e, v, &cam, 0);
    br_update(e, 0);
    br_draw(e, v);
    glfinish();
    double tbuild = br_hostclock(0) - t0;
    double *cu = malloc(sizeof(double) * (size_t)frames), *cd = malloc(sizeof(double) * (size_t)frames);
    double *gp = malloc(sizeof(double) * (size_t)frames), *wall = malloc(sizeof(double) * (size_t)frames);
    int ng = 0;
    double pc = 0, ps = 0, pu = 0;
    br_stats st = {0};
    double t = 0;
    for (int i = 0; i < frames + 30; i++) {
        t += 1.0 / 60;
        if (line && i % 150 == 0) scene_line_move(e, &L, t, i / 150);   // a new PLC report every 2.5 s
        if (!line && !strcmp(name, "cad")) {   // the CAD view orbits
            br_camera c = br_orbit(cam, (float)i * 0.004f, 0, 1);
            br_view_set_camera(e, v, &c, 0);
        }
        double w0 = br_hostclock(0);
        br_update(e, t);
        double w1 = br_hostclock(0);
        br_draw(e, v);
        double w2 = br_hostclock(0);
        glfinish();
        double w3 = br_hostclock(0);
        st = br_view_stats(e, v);
        if (i >= 30) {
            int k = i - 30;
            cu[k] = (w1 - w0) * 1e3;
            cd[k] = (w2 - w1) * 1e3;
            wall[k] = (w3 - w0) * 1e3;
            if (st.gpu_total_ms > 0) gp[ng++] = st.gpu_total_ms;
            pc += st.cpu_cull_ms; ps += st.cpu_shadow_ms; pu += st.cpu_submit_ms;
        }
    }
    br_stats last = st;
    stat_t su = stats(cu, frames), sd = stats(cd, frames), sg = stats(gp, ng), sw = stats(wall, frames);
    // idle: stop everything that moves, let refinement finish, then measure
    for (int32_t s = 1; s <= e->nodes.hi; s++)
        for (int c = 0; c < BR_NCHANNELS; c++)
            if ((e->nodes.gen[s] & 1) && e->motion[s][c] >= 0) { br_node n = {br__handle(&e->nodes, s)}; br_stop(e, n, c); }
    int settle = 0;
    for (int i = 0; i < 100 && br_wake(e) <= t + 1; i++) { t += 1.0 / 60; br_update(e, t); settle += br_draw(e, v); }
    glfinish();
    int idle_n = 100000, drew = 0;
    double i0 = br_hostclock(0);
    for (int i = 0; i < idle_n; i++) {
        t += 1.0 / 60;
        br_update(e, t);
        drew += br_draw(e, v);
    }
    double idle_us = (br_hostclock(0) - i0) / idle_n * 1e6;
    printf("%-9s %dx%d  build %.0f ms  nodes %d drawn %d tris %.2fM cmds %d calls %d\n", name, w, h, tbuild * 1e3,
           e->ndrawable, last.drawn, (double)last.triangles / 1e6, last.commands, last.calls);
    printf("  frame (motion): cpu update %.3f/%.3f ms  cpu draw %.3f/%.3f ms  gpu %.2f/%.2f ms  wall %.2f/%.2f/%.2f ms (mean/p95[/max])\n",
           su.mean, su.p95, sd.mean, sd.p95, sg.mean, sg.p95, sw.mean, sw.p95, sw.max);
    printf("  cpu draw (mean): cull %.2f shadow lists %.2f submit %.2f of %.2f ms\n", pc / frames, ps / frames, pu / frames, sd.mean);
    printf("  gpu passes (last): shadow %.2f prepass %.2f ao %.2f opaque %.2f blend %.2f post %.2f ms; cascades drawn %d\n",
           last.gpu_ms[0], last.gpu_ms[1], last.gpu_ms[2], last.gpu_ms[3], last.gpu_ms[4], last.gpu_ms[5], last.shadow_maps_drawn);
    printf("  idle: %.3f us per update+draw, %d frames drawn in %d (after %d settling frames); wake %s\n", idle_us, drew, idle_n,
           settle, br_wake(e) > 1e300 ? "never" : "soon");
    printf("  memory: rss %.1f MiB, gpu %.1f MiB\n", rss_kb() / 1024.0, (double)last.gpu_bytes / (1 << 20));
    fflush(stdout);
    br_free(e);
    br_freechain(&a);
    free(cu); free(cd); free(gp); free(wall);
}

// The HMI loop as an application runs it: draw when br_wake says, sleep
// otherwise. 20 seconds: the hoists get one move at 2 s (about 4.5 s of
// motion), then nothing. Reports CPU time, frames drawn, GPU busy time.
static void hmi_loop(int w, int h)
{
    br_arena a = br_newarena(1 << 26);
    br_host host = {0};
    host.glproc = br_hostgl();
    host.diag = diag;
    br_engine *e = br_new(&a, 0, &host);
    br_clock_set(e, br_hostclock, 0);
    sc_line_t L = scene_line(e);
    br_view v = br_view_make(e, &(br_viewdesc){.width = w, .height = h, .features = BR_SHADOWS | BR_GRID});
    br_view_set_camera(e, v, &(br_camera){.position = {-14, 13, 18}, .target = {-4, 1, 0}, .fov = 0.8f}, 0);
    struct timespec c0, c1;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c0);
    double t0 = br_hostclock(0), gpu = 0, next_report = 2;
    int frames = 0, wakeups = 0, moved = 0;
    for (;;) {
        double now = br_hostclock(0) - t0;
        if (now >= 20) break;
        if (!moved && now >= 2) { scene_line_move(e, &L, now, 0); moved = 1; }
        br_update(e, now);
        if (br_draw(e, v)) { frames++; glfinish(); gpu += br_view_stats(e, v).gpu_total_ms; }
        wakeups++;
        double wake = br_wake(e);
        // a display-paced host waits for vsync (16.7 ms) while drawing, and
        // sleeps until the next wake, or the next app event, otherwise
        double until = wake <= now ? now + 1.0 / 60 : wake;
        if (!moved && until > 2) until = 2;          // the app's own event (a PLC report)
        if (until > now + 1) until = now + 1;        // and its 1 Hz housekeeping
        if (until > 20) until = 20;
        br_hostsleep(until - (br_hostclock(0) - t0));
        if (now > next_report) next_report += 2;
    }
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c1);
    double cpu = (double)(c1.tv_sec - c0.tv_sec) + (double)(c1.tv_nsec - c0.tv_nsec) * 1e-9;
    printf("hmi-loop  %dx%d  20 s: %d frames drawn, %d wakeups, process CPU %.0f ms (%.2f%% of one core), GPU busy ~%.0f ms\n",
           w, h, frames, wakeups, cpu * 1e3, cpu / 20 * 100, gpu);
    br_free(e);
    br_freechain(&a);
}

// A host that shows the picture through the CPU (a software compositor's
// box): a turning cube, 3 s each way, counting pictures delivered.
static void readback(int w, int h)
{
    br_arena a = br_newarena(1 << 24);
    br_host host = {0};
    host.glproc = br_hostgl();
    host.diag = diag;
    br_engine *e = br_new(&a, 0, &host);
    br_node cube = br_node_make(e, &(br_nodedesc){.mesh = br_box(e, (br_v3){1, 1, 1}),
                                                  .mat = br_mat_make(e, &(br_matdesc){.color = {0.8f, 0.4f, 0.2f, 1}, .roughness = 0.5f})});
    br_move(e, cube, BR_ROT, &(br_motion){.kind = BR_RATE, .rate = {0, 1, 0, 0}});
    br_light_make(e, &(br_lightdesc){.kind = BR_SUN, .direction = {-0.4f, -0.7f, -0.6f}, .intensity = 3, .shadows = 1});
    br_view v = br_view_make(e, &(br_viewdesc){.width = w, .height = h, .features = BR_SHADOWS | BR_SKY});
    br_view_set_camera(e, v, &(br_camera){.position = {2.5f, 2, 3}, .target = {0, 0, 0}}, 0);
    uint8_t *rgba = malloc((size_t)w * h * 4);
    for (int mode = 0; mode < 2; mode++) {
        double t0 = br_hostclock(0), now = 0;
        int drawn = 0, shown = 0, bad = 0;
        while ((now = br_hostclock(0) - t0) < 3) {
            br_update(e, 100 * mode + now);
            int got;
            if (mode == 0) got = br_draw(e, v) && ++drawn && br_view_read(e, v, rgba);
            else {
                if (br_draw(e, v)) { drawn++; br_view_read_begin(e, v); }
                got = br_view_read_end(e, v, rgba);
            }
            if (got) {
                shown++;
                uint8_t const *c = rgba + ((size_t)(h / 2) * w + w / 2) * 4;   // the cube is in the middle
                bad += !(c[0] > c[2]);
            }
        }
        printf("readback  %dx%d  %s: %.1f pictures shown a second (%d drawn, %d shown in 3 s%s)\n", w, h,
               mode ? "br_view_read_begin/end" : "br_draw + br_view_read", shown / 3.0, drawn, shown, bad ? ", SOME WRONG" : "");
    }
    free(rgba);
    br_free(e);
    br_freechain(&a);
}

int main(int argc, char **argv)
{
    char const *which = argc > 1 ? argv[1] : "all";
    int w = argc > 3 ? atoi(argv[2]) : 1280, h = argc > 3 ? atoi(argv[3]) : 720;
    int frames = argc > 4 ? atoi(argv[4]) : 300;
    if (!br_hostgl()) { printf("no headless GL\n"); return 1; }
    glfinish = (void (*)(void))br_hostgl()(0, "glFinish");
    printf("brayer bench on %s\n", br_hostgl_renderer());
    if (!strcmp(which, "hmi-loop")) { hmi_loop(w, h); return 0; }
    if (!strcmp(which, "readback")) { readback(w, h); return 0; }
    char const *all[] = {"line", "line-rich", "cad", "game"};
    for (int i = 0; i < 4; i++)
        if (!strcmp(which, "all") || !strcmp(which, all[i])) run(all[i], w, h, frames);
    return 0;
}
