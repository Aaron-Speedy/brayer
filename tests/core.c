// CPU-side tests: no GPU. Motion (values, continuity of blends, limits,
// paths, wake times), the hierarchy, handles and pools, picking, arena
// exhaustion, and determinism with workers. Exits nonzero on failure.
#define BRAYER_IMPLEMENTATION
#define BRAYER_HOSTED
#include "../brayer.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static int ndiag;
static void diag(void *c, br_diag const *d) { (void)c; (void)d; ndiag++; }

static br_engine *mk(br_arena *a, br_desc const *d)
{
    br_host h = {0};
    h.diag = diag;
    return br_new(a, d, &h);
}

static float near(float a, float b) { return fabsf(a - b); }

static void test_motion(void)
{
    br_arena a = br_newarena(1 << 20);
    br_engine *e = mk(&a, 0);
    br_node n = br_node_make(e, 0);
    br_update(e, 0);
    CHECK(br_wake(e) > 1e300, "idle engine wakes never");

    // rate with limits: 2 m/s from 0, held at 5, soft over 0.5 m
    br_move(e, n, BR_POS, &(br_motion){.kind = BR_RATE, .start = 0, .rate = {2, 0, 0}, .limited = 1,
                                        .lo = {0, 0, 0}, .hi = {5, 0, 0}, .soft = 0.5f});
    br_update(e, 1);
    CHECK(near(br_shown(e, n, BR_POS).x, 2) < 1e-5f, "rate at 1 s: %f", br_shown(e, n, BR_POS).x);
    CHECK(br_wake(e) == 1, "moving: wake now");
    br_update(e, 2.4);
    float x = br_shown(e, n, BR_POS).x;
    CHECK(x < 5 && x > 4.5f, "soft limit approach: %f", x);
    float prev = x;
    int mono = 1;
    for (double t = 2.4; t < 6; t += 0.01) {
        br_update(e, t);
        float v = br_shown(e, n, BR_POS).x;
        if (v < prev - 1e-6f || v > 5 + 1e-5f) mono = 0;
        prev = v;
    }
    CHECK(mono, "soft limit is monotone and never passes the limit");
    br_update(e, 10);
    CHECK(near(br_shown(e, n, BR_POS).x, 5) < 1e-3f, "settles at the limit: %f", br_shown(e, n, BR_POS).x);
    CHECK(!br_moving(e, n, BR_POS) && br_wake(e) > 1e300, "finished motion: wake never");

    // a motion that starts later: wake at its start
    br_move(e, n, BR_POS, &(br_motion){.kind = BR_TWEEN, .start = 20, .to = {1, 2, 3, 0}, .duration = 2, .ease = BR_EASE_INOUT});
    br_update(e, 11);
    CHECK(br_wake(e) == 20, "future start: wake at 20, got %f", br_wake(e));
    br_update(e, 21);
    br_v4 m = br_shown(e, n, BR_POS);
    CHECK(near(m.x, 3) < 0.01f && near(m.y, 1) < 0.01f, "tween midpoint from (5,0,0): %f %f", m.x, m.y);
    br_update(e, 22.5);
    m = br_shown(e, n, BR_POS);
    CHECK(near(m.x, 1) < 1e-5f && near(m.z, 3) < 1e-5f, "tween end");

    // retargeting with blend: no jump in value, no jump in speed
    br_move(e, n, BR_POS, &(br_motion){.kind = BR_RATE, .start = 30, .from = {0, 0, 0, 0}, .rate = {1, 0, 0}});
    br_update(e, 31);
    float x0 = br_shown(e, n, BR_POS).x;   // 1.0, moving at 1 m/s
    // the PLC now says: it was at 1.3 at t=31, moving at 1.2 m/s (a late, corrected report)
    br_move(e, n, BR_POS, &(br_motion){.kind = BR_RATE, .start = 31, .from = {1.3f, 0, 0, 0}, .rate = {1.2f, 0, 0}, .blend = 0.3f});
    br_update(e, 31);
    float x1 = br_shown(e, n, BR_POS).x;
    CHECK(near(x0, x1) < 1e-4f, "blend: no jump (%f vs %f)", x0, x1);
    br_update(e, 31.0001);
    float v1 = (br_shown(e, n, BR_POS).x - x1) / 0.0001f;
    CHECK(near(v1, 1.0f) < 0.05f, "blend: speed kept at the switch (%f)", v1);
    br_update(e, 32);
    CHECK(near(br_shown(e, n, BR_POS).x, 1.3f + 1.2f) < 1e-3f, "blend converges onto the new path: %f", br_shown(e, n, BR_POS).x);
    // the largest step between 1 ms samples stays near the speeds involved
    br_move(e, n, BR_POS, &(br_motion){.kind = BR_RATE, .start = 32, .from = {0, 0, 0, 0}, .rate = {0, 0, 0}, .blend = 0.25f});
    float last = br_shown(e, n, BR_POS).x, worst = 0;
    for (double t = 32; t < 33; t += 0.001) {
        br_update(e, t);
        float v = br_shown(e, n, BR_POS).x;
        worst = fmaxf(worst, fabsf(v - last) / 0.001f);
        last = v;
    }
    CHECK(worst < 25, "stop with blend: peak speed %f m/s for a 2.5 m correction", worst);
    CHECK(near(last, 0) < 1e-3f, "stop with blend ends at the new value: %f", last);

    // rotation at a rate: a quarter turn a second about y
    br_move(e, n, BR_ROT, &(br_motion){.kind = BR_RATE, .start = 40, .from = {0, 0, 0, 1}, .rate = {0, 1.5707963f, 0}});
    br_update(e, 41);
    br_v3 r = br_qrot(br_shown(e, n, BR_ROT), (br_v3){1, 0, 0});
    CHECK(near(r.x, 0) < 1e-4f && near(r.z, -1) < 1e-4f, "rotation rate: (%f %f %f)", r.x, r.y, r.z);
    CHECK(br_wake(e) == 41, "endless rotation keeps waking");
    // retarget a spinning rotation onto a stop with blend: the angular
    // speed carries through the switch (no snap in how fast it turns)
    br_update(e, 41.5);
    br_quat q0 = br_shown(e, n, BR_ROT);
    br_move(e, n, BR_ROT, &(br_motion){.kind = BR_TWEEN, .start = 41.5, .to = br_axis_angle((br_v3){0, 1, 0}, 2.5f), .duration = 0.5f, .blend = 0.4f});
    br_update(e, 41.5);
    br_quat q1 = br_shown(e, n, BR_ROT);
    br_update(e, 41.501);
    br_quat q2 = br_shown(e, n, BR_ROT);
    float ang0 = br__len(br__qlog(br_qmul(q1, br__qconj(q0))));
    float spin = br__len(br__qlog(br_qmul(q2, br__qconj(q1)))) / 0.001f;
    CHECK(ang0 < 1e-3f, "rotation blend: no jump (%f rad)", ang0);
    CHECK(near(spin, 1.5707963f) < 0.08f, "rotation blend: angular speed kept (%f rad/s)", spin);
    br_stop(e, n, BR_ROT);
    br_update(e, 42);
    r = br_qrot(br_shown(e, n, BR_ROT), (br_v3){1, 0, 0});
    CHECK(fabsf(br__len(r) - 1) < 1e-4f, "stop keeps a unit rotation");

    // a path, linear, looping
    float times[3] = {0, 1, 2}, vals[12] = {0, 0, 0, 0, 10, 0, 0, 0, 0, 0, 0, 0};
    br_move(e, n, BR_POS, &(br_motion){.kind = BR_PATH, .start = 50, .times = times, .values = vals, .nkeys = 3, .loop = 1});
    br_update(e, 50.5);
    CHECK(near(br_shown(e, n, BR_POS).x, 5) < 1e-4f, "path at 0.5");
    br_update(e, 53.25);
    CHECK(near(br_shown(e, n, BR_POS).x, 7.5f) < 1e-4f, "path loops: %f", br_shown(e, n, BR_POS).x);
    // tint wave (an alarm pulse)
    br_move(e, n, BR_TINT, &(br_motion){.kind = BR_WAVE, .start = 60, .from = {1, 0.5f, 0.5f, 1}, .amp = {0, 0.5f, 0.5f, 0}, .period = 1});
    br_update(e, 60.25);
    CHECK(near(br_shown(e, n, BR_TINT).y, 1) < 1e-4f, "tint wave peak");
    br_freechain(&a);
}

static void test_tree(void)
{
    br_arena a = br_newarena(1 << 20);
    br_engine *e = mk(&a, 0);
    br_mesh box = br_box(e, (br_v3){1, 1, 1});
    br_node p = br_node_make(e, &(br_nodedesc){.position = {10, 0, 0}});
    br_node c = br_node_make(e, &(br_nodedesc){.parent = p, .mesh = box, .position = {0, 1, 0}, .scale = {2, 2, 2}});
    br_update(e, 0);
    br_m4 w = br_node_world(e, c);
    CHECK(near(w.m[12], 10) < 1e-5f && near(w.m[13], 1) < 1e-5f, "child world position");
    br_v3 lo, hi;
    CHECK(br_node_bounds(e, p, &lo, &hi) && near(lo.x, 9) < 1e-5f && near(hi.y, 2) < 1e-5f, "subtree bounds");
    // walking the tree, and descriptions read back (1.1)
    br_node c2 = br_node_make(e, &(br_nodedesc){.parent = p});
    int kids = 0;
    for (br_node k = br_node_child(e, p); k.id; k = br_node_next(e, k)) kids += k.id == c.id || k.id == c2.id;
    CHECK(kids == 2 && br_node_child(e, c).id == 0, "children walked: %d", kids);
    CHECK(br_node_child(e, (br_node){0}).id == p.id, "the first top-level node");
    br_mat m = br_mat_make(e, &(br_matdesc){.metallic = 1});
    br_matdesc md = br_mat_get(e, m);
    CHECK(md.metallic == 1 && md.roughness == 0.5f, "material read back with defaults: %f %f", md.metallic, md.roughness);
    br_light l = br_light_make(e, &(br_lightdesc){.kind = BR_POINT, .intensity = 7});
    CHECK(br_light_get(e, l).intensity == 7, "light read back");
    // the parent moves; the child follows without being touched
    br_move(e, p, BR_POS, &(br_motion){.kind = BR_RATE, .from = {10, 0, 0, 0}, .rate = {0, 0, 1}});
    br_update(e, 2);
    w = br_node_world(e, c);
    CHECK(near(w.m[14], 2) < 1e-5f, "child follows moving parent: %f", w.m[14]);
    // dropping the parent drops the child; stale handles are refused
    br_node_drop(e, p);
    int before = ndiag;
    br_node_set_flags(e, c, BR_HIDDEN);
    CHECK(ndiag == before + 1, "stale child handle reported");
    br_node again = br_node_make(e, 0);
    CHECK(again.id != c.id && again.id != p.id, "reused slot gets a new handle");
    br_freechain(&a);
}

// Camera paths (1.1): through the keys, looping, waking the host while on
// the path, ending on the last key.
static void test_camera_path(void)
{
    br_arena a = br_newarena(1 << 20);
    br_engine *e = mk(&a, 0);
    br_view v = br_view_make(e, &(br_viewdesc){.width = 100, .height = 100});
    br_camera k[4] = {{.position = {0, 1, 5}}, {.position = {5, 1, 0}}, {.position = {0, 1, -5}}, {.position = {-5, 1, 0}}};
    float t[4] = {0, 1, 2, 3};
    br_view_camera_path(e, v, k, t, 4, 10, 0);
    br_update(e, 11);
    br_draw(e, v);
    br_camera c = br_view_get_camera(e, v);
    CHECK(near(c.position.x, 5) < 1e-4f && near(c.position.z, 0) < 1e-4f, "on key 1 at its time: %f %f", c.position.x, c.position.z);
    br_update(e, 11.5);
    CHECK(br_wake(e) <= 11.5, "a camera path keeps the host drawing");
    br_draw(e, v);
    c = br_view_get_camera(e, v);
    CHECK(c.position.x > 0 && c.position.z < 0, "between keys 1 and 2: %f %f", c.position.x, c.position.z);
    br_update(e, 20);
    br_draw(e, v);
    c = br_view_get_camera(e, v);
    CHECK(near(c.position.x, -5) < 1e-4f, "the path ends on its last key");
    br_update(e, 21);
    br_draw(e, v);
    CHECK(br_wake(e) > 1e300, "an ended path asks for no frames");
    br_view_camera_path(e, v, k, t, 4, 30, 1);
    br_update(e, 30 + 3 + 1);   // a loop of 3 s: one second in
    br_draw(e, v);
    c = br_view_get_camera(e, v);
    CHECK(near(c.position.x, 5) < 1e-4f, "a looping path comes round: %f", c.position.x);
    br_freechain(&a);
}

static void test_pick(void)
{
    br_arena a = br_newarena(1 << 20);
    br_engine *e = mk(&a, 0);
    br_mesh s = br_sphere(e, 1, 32);
    br_node n1 = br_node_make(e, &(br_nodedesc){.mesh = s, .position = {0, 0, -5}, .user = 7});
    br_node_make(e, &(br_nodedesc){.mesh = s, .position = {0, 0, -10}, .user = 8});
    br_view v = br_view_make(e, &(br_viewdesc){.width = 200, .height = 100});
    br_view_set_camera(e, v, &(br_camera){.position = {0, 0, 0}, .target = {0, 0, -1}}, 0);
    br_update(e, 0);
    br_hit h;
    CHECK(br_pick(e, v, 100, 50, &h) && h.user == 7, "pick the nearer sphere");
    CHECK(near(h.distance, 4) < 0.01f && near(h.normal.z, 1) < 0.02f, "hit distance %f normal z %f", h.distance, h.normal.z);
    CHECK(!br_pick(e, v, 5, 5, &h), "miss in the corner");
    br_node_set_flags(e, n1, BR_NO_PICK);
    br_update(e, 0);
    CHECK(br_pick(e, v, 100, 50, &h) && h.user == 8, "no-pick nodes are passed through");
    br_v3 sp = br_project(e, v, (br_v3){0, 0, -5});
    CHECK(near(sp.x, 100) < 0.01f && near(sp.y, 50) < 0.01f && near(sp.z, 5) < 1e-4f, "projection to pixels");
    // a scaled, turned instance
    br_node_place(e, n1, (br_v3){3, 0, -5}, br_axis_angle((br_v3){0, 1, 0}, 0.7f), (br_v3){2, 0.5f, 1});
    br_node_set_flags(e, n1, 0);
    br_update(e, 0);
    CHECK(br_raycast(e, (br_v3){3, 5, -5}, (br_v3){0, -1, 0}, 0, &h) && near(h.distance, 4.5f) < 0.01f,
          "ray down onto a squashed sphere: %f", h.distance);
    br_freechain(&a);
}

static void test_limits(void)
{
    // pools: the node pool is full at max_nodes
    br_arena a = br_newarena(1 << 20);
    br_engine *e = mk(&a, &(br_desc){.max_nodes = 100, .max_meshes = 4});
    int made = 0;
    for (int i = 0; i < 200; i++) made += br_node_make(e, 0).id != 0;
    CHECK(made == 100, "max_nodes honoured: %d", made);
    int meshes = 0;
    for (int i = 0; i < 10; i++) meshes += br_box(e, (br_v3){1, 1, 1}).id != 0;
    CHECK(meshes == 4, "max_meshes honoured: %d", meshes);
    // bad input is refused, not crashed on
    uint32_t idx[3] = {0, 1, 99};
    br_v3 pos[3] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    CHECK(br_mesh_make(e, &(br_meshdata){.positions = pos, .nvertices = 3, .indices = idx, .nindices = 3}).id == 0, "index out of range refused");
    br_move(e, (br_node){12345}, BR_POS, &(br_motion){.kind = BR_HOLD});
    br_freechain(&a);
    // an arena too small for the engine: null, no crash; every size up to
    // the one that works fails cleanly
    static char block[1 << 21];
    int ok_at = -1;
    for (int sz = 1024; sz <= (1 << 21); sz *= 2) {
        br_arena f = {block, block + sz, 0, 0, 0, 0};
        br_engine *x = mk(&f, &(br_desc){.max_nodes = 256, .max_motions = 64, .max_keys = 256, .vertex_bytes = 1 << 16, .index_bytes = 1 << 16});
        if (x && ok_at < 0) ok_at = sz;
        if (x) {
            // meshes in a nearly full arena fail cleanly too
            for (int i = 0; i < 50; i++) br_sphere(x, 1, 64);
        }
    }
    CHECK(ok_at > 0, "an engine fits in 2 MiB");
    // br_footprint holds what br_new takes (no GPU), and not much more
    br_desc ds[3] = {{0}, {.max_nodes = 50000, .max_motions = 9000}, {.max_nodes = 300, .max_keys = 100}};
    for (int i = 0; i < 3; i++) {
        ptrdiff_t fp = br_footprint(&ds[i]);
        char *m = malloc((size_t)fp);
        br_arena fa = {m, m + fp, 0, 0, 0, 0};
        br_engine *x = mk(&fa, &ds[i]);
        ptrdiff_t used = fa.beg - m;
        CHECK(x && used <= fp && used > fp * 0.85, "footprint %td for %td used", fp, used);
        free(m);
    }
}

// Generated shapes: every normal is unit, agrees with the analytic normal
// of the surface (at the centroid of each triangle it belongs to), and
// faces the way the triangle winds (counter-clockwise from outside, as
// back faces are culled); smooth shapes have one normal where seams meet.
static br_v3 analytic(int kind, br_v3 a, br_v3 c)
{
    float rho = sqrtf(c.x * c.x + c.z * c.z), e = 1e-4f;
    switch (kind) {
    case BR__BOX: {
        float qx = fabsf(c.x) / a.x, qy = fabsf(c.y) / a.y, qz = fabsf(c.z) / a.z;
        if (qx >= qy && qx >= qz) return (br_v3){c.x > 0 ? 1.0f : -1.0f, 0, 0};
        if (qy >= qz) return (br_v3){0, c.y > 0 ? 1.0f : -1.0f, 0};
        return (br_v3){0, 0, c.z > 0 ? 1.0f : -1.0f};
    }
    case BR__SPHERE: return br__norm(c);
    case BR__CYLINDER:
        if (c.y < e) return (br_v3){0, -1, 0};
        if (c.y > a.y - e) return (br_v3){0, 1, 0};
        return (br_v3){c.x / rho, 0, c.z / rho};
    case BR__CONE:
        if (c.y < e) return (br_v3){0, -1, 0};
        return br__norm((br_v3){c.x / rho, a.x / a.y, c.z / rho});
    case BR__PLANE: return (br_v3){0, 1, 0};
    default: return br__norm(br__sub(c, br__mul((br_v3){c.x, 0, c.z}, a.x / rho)));
    }
}

static void test_shapes(void)
{
    static br_v3 p[8192], n[8192];
    static br_v2 uv[8192];
    static uint32_t ix[32768];
    br_v3 args[] = {{1, 2, 3}, {0.6f, 0, 0}, {0.5f, 1, 0}, {0.5f, 1, 0}, {12, 12, 0}, {0.6f, 0.18f, 0}};
    char const *names[] = {"box", "sphere", "cylinder", "cone", "plane", "torus"};
    for (int k = BR__BOX; k <= BR__TORUS; k++) {
        br__shape s = {p, n, uv, ix, 0, 0};
        br__shape_gen(&s, k, args[k], 0);
        int unit = 1, agree = 1, wound = 1, seams = 1;
        float worst = 1;
        for (int v = 0; v < s.nv; v++) unit &= fabsf(br__len(n[v]) - 1) < 1e-4f;
        for (int t = 0; t < s.ni; t += 3) {
            br_v3 a = p[ix[t]], b = p[ix[t + 1]], c = p[ix[t + 2]];
            br_v3 an = analytic(k, k == BR__BOX ? br__mul(args[k], 0.5f) : args[k], br__mul(br__add(br__add(a, b), c), 1 / 3.0f));
            wound &= br__dot(br__norm(br__cross(br__sub(b, a), br__sub(c, a))), an) > 0.9f;
            for (int i = 0; i < 3; i++) worst = fminf(worst, br__dot(n[ix[t + i]], an));
        }
        agree = worst > 0.95f;
        if (k == BR__SPHERE || k == BR__TORUS)   // smooth: one normal per point
            for (int u = 0; u < s.nv; u++)
                for (int v = u + 1; v < s.nv; v++)
                    if (br__len(br__sub(p[u], p[v])) < 1e-5f && br__dot(n[u], n[v]) < 0.9999f) seams = 0;
        CHECK(unit && agree && wound && seams, "%s: unit %d, normals agree with the surface %d (worst cos %.3f), "
              "wound outward %d, continuous at seams %d", names[k], unit, agree, worst, wound, seams);
    }
}

// Long-running apps make and drop things for as long as they run: the
// engine's arena must not grow once the churn is steady.
static void test_churn(void)
{
    br_arena a = br_newarena(1 << 20);
    br_engine *e = mk(&a, 0);
    br_str glb = br_readfile(&a, "fuzz/seeds/glb.bin");
    CHECK(glb.data != 0, "seed glb.bin present");
    glb.data++;
    glb.len--;
    ptrdiff_t at_10 = 0;
    for (int round = 0; round < 60; round++) {
        br_mesh m = br_sphere(e, 1, 24);
        br_shader sh = br_shader_make(e, BR_S("void br_surface(inout br_surf s) { s.roughness = 0.3; }"), BR_S(""));
        br_mat mt = br_mat_make(e, &(br_matdesc){.shader = sh});
        br_node n = br_node_make(e, &(br_nodedesc){.mesh = m, .mat = mt});
        br_update(e, round * 0.1);
        br_hit h;
        br_raycast(e, (br_v3){0, 0, 5}, (br_v3){0, 0, -1}, 0, &h);   // builds the BVH
        br_arena s = br_newarena(1 << 16);
        br_gltf g;
        br_gltf_load(e, &s, glb, 0, &g);
        br_anim_play(e, g.anims[0], round * 0.1, 1, 1);
        br_update(e, round * 0.1 + 0.05);
        br_gltf_drop(e, &g);
        br_freechain(&s);
        br_node_drop(e, n);
        br_mat_drop(e, mt);
        br_shader_drop(e, sh);
        br_mesh_drop(e, m);
        // arena use: all blocks the growable arena holds
        ptrdiff_t used = 0;
        for (void *c = a.chain; c; c = *(void **)c) used += ((ptrdiff_t *)c)[1];
        used -= a.end - a.beg;
        if (round == 10) at_10 = used;
        if (round == 59) CHECK(used <= at_10, "arena grew under steady churn: %td after 10 rounds, %td after 60", at_10, used);
    }
    br_freechain(&a);
}

// Workers give the same result as none: motions and culling.
typedef struct { int dummy; } nothing;
static void test_workers(void)
{
    uint64_t hash[2] = {0, 0};
    for (int run = 0; run < 2; run++) {
        br_arena a = br_newarena(1 << 22);
        br_host h = {0};
        h.workers = run ? br_hostthreads(4) : 0;
        br_engine *e = br_new(&a, &(br_desc){.max_nodes = 20000, .max_motions = 20000}, &h);
        br_mesh m = br_box(e, (br_v3){1, 1, 1});
        br_node ns[5000];
        for (int i = 0; i < 5000; i++) {
            ns[i] = br_node_make(e, &(br_nodedesc){.mesh = m, .position = {(float)(i % 70), 0, (float)(i / 70)}});
            br_move(e, ns[i], BR_ROT, &(br_motion){.kind = BR_RATE, .rate = {0, 0.001f * (float)i, 0}});
            br_move(e, ns[i], BR_POS, &(br_motion){.kind = BR_WAVE, .from = {(float)(i % 70), 0, (float)(i / 70), 0}, .amp = {0, 1, 0, 0}, .period = 1 + (float)(i % 7)});
        }
        uint64_t hh = 1469598103934665603ull;
        for (int f = 0; f < 30; f++) {
            br_update(e, f * 0.016);
            for (int i = 0; i < 5000; i += 7) {
                br_m4 w = br_node_world(e, ns[i]);
                uint32_t b[16];
                memcpy(b, w.m, 64);
                for (int k = 0; k < 16; k++) hh = (hh ^ b[k]) * 1099511628211ull;
            }
        }
        hash[run] = hh;
        br_freechain(&a);
    }
    CHECK(hash[0] == hash[1], "same results with 4 workers as with none");
}

int main(void)
{
    test_motion();
    test_tree();
    test_camera_path();
    test_pick();
    test_shapes();
    test_limits();
    test_churn();
    test_workers();
    printf("core: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
