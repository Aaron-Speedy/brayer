// viewer.c: a CAD and glTF viewer. Opens any .gltf or .glb (a path on the
// command line, or "Open a model" in the palette), frames it, and orbits.
// Click a part to select it (outlined); isolate it, ghost the rest, or cut
// the model with a section plane (custom surface code: the cut faces are
// filled with a flat cap color, so the inside reads).
//   viewer [model.gltf|model.glb]
#include "common/app.h"

enum { CMD_OPEN = 1, CMD_ISOLATE, CMD_SHOWALL, CMD_SECTION, CMD_SECTION_FWD, CMD_SECTION_BACK, CMD_FRAME, CMD_TURNTABLE };

typedef struct {
    br_gltf g;
    int loaded;
    br_node picked;
    int section;
    float cut;          // the section plane's place, 0 to 1 across the model
    br_shader cutter;
    char path[1024];
} viewer;

static char const *viewer_arg;   // a model given on the command line

// Hides every node whose subtree does not hold `keep` (keep == {0}: shows all).
static int viewer_hide(app *a, br_node n, br_node keep)
{
    int holds = keep.id == 0 || n.id == keep.id;
    if (n.id == keep.id) {
        br_node_set_flags(a->e, n, BR_OUTLINE1);
        return 1;
    }
    for (br_node c = br_node_child(a->e, n); c.id; c = br_node_next(a->e, c)) holds |= viewer_hide(a, c, keep);
    br_node_set_flags(a->e, n, holds ? 0 : BR_HIDDEN);
    return holds;
}

static void viewer_select(app *a, viewer *v, br_node n)
{
    if (v->picked.id) br_node_set_flags(a->e, v->picked, 0);
    v->picked = n;
    if (n.id) br_node_set_flags(a->e, n, BR_OUTLINE1);
}

// The section: every material gets the cutting code (and both faces, so
// the inside shows); the plane is br_params[0] (normal, offset).
static void viewer_apply_section(app *a, viewer *v)
{
    br_v3 lo = v->g.lo, hi = v->g.hi;
    float x = lo.x + (hi.x - lo.x) * v->cut;
    for (int i = 0; i < v->g.nmaterials; i++) {
        br_matdesc m = br_mat_get(a->e, v->g.materials[i]);
        m.shader = v->section ? v->cutter : (br_shader){0};
        m.params[0] = (br_v4){1, 0, 0, x};
        if (v->section) m.flags |= BR_MAT_DOUBLE_SIDED;
        br_mat_set(a->e, v->g.materials[i], &m);
    }
}

static void viewer_frame_model(app *a, viewer *v, float glide)
{
    br_camera c = br_view_get_camera(a->e, a->view);
    c.position = (br_v3){1, 0.7f, 1.4f};
    c.target = (br_v3){0, 0, 0};
    c.fov = 0.7f;
    c = br_frame_box(c, v->g.lo, v->g.hi, (float)a->w / (float)a->h);
    br_view_set_camera(a->e, a->view, &c, glide);
    a->home = c;
}

static int viewer_open(app *a, viewer *v, char const *path)
{
    if (v->loaded) {
        br_gltf_drop(a->e, &v->g);
        v->loaded = 0;
        v->picked = (br_node){0};
    }
    if (!app_load_gltf(a, path, &v->g)) {
        app_toast(a, "Could not open that file");
        return 0;
    }
    v->loaded = 1;
    snprintf(v->path, sizeof v->path, "%s", path);
    for (int i = 0; i < v->g.nanims; i++) br_anim_play(a->e, v->g.anims[i], a->now, 1, 1);
    // a ground under it, a little below
    v->section = 0;
    v->cut = 0.5f;
    viewer_frame_model(a, v, 0);
    return 1;
}

static void viewer_open_cb(app *a, char const *path)
{
    viewer *v = a->state;
    if (path[0]) viewer_open(a, v, path);
}

static void viewer_init(app *a)
{
    viewer *v = a->state = calloc(1, sizeof *v);
    br_engine *e = a->e;
    // a soft studio: the loft HDR for light and reflections, a sun for
    // shadows, a ground grid for scale
    app_hdr_env(a, "photo_studio_loft_hall", 0.9f, 0.6f, 0.0f);
    br_light_make(e, &(br_lightdesc){.kind = BR_SUN, .direction = {-0.5f, -1, -0.3f}, .intensity = 2.0f, .shadows = 1});
    v->cutter = br_shader_make(e, BR_S("void br_surface(inout br_surf s) {\n"
                                       "    if (dot(s.world, br_params[0].xyz) > br_params[0].w) discard;\n"
                                       "    if (!gl_FrontFacing) { s.unlit = true; s.color = vec4(0.9, 0.35, 0.08, 1.0); }\n"
                                       "}\n"),
                               BR_S(""));
    a->vd = (br_viewdesc){.features = BR_SHADOWS | BR_AO | BR_OUTLINE | BR_GRID | BR_REFINE,
                          .background = {0.16f, 0.17f, 0.19f, 1}, .outline_colors = {{1, 0.55f, 0.1f, 1}},
                          .outline_width = 2.5f, .min_pixels = 1.5f, .grid_color = {0.5f, 0.5f, 0.5f, 0.35f}};
    char path[1024];
    snprintf(path, sizeof path, APP_ASSETS "/models/drill_press_01/drill_press_01.gltf");
    viewer_open(a, v, viewer_arg ? viewer_arg : path);
}

static void viewer_pick(app *a, br_hit const *h, int hit)
{
    viewer *v = a->state;
    viewer_select(a, v, hit ? h->node : (br_node){0});
    if (hit) {
        char s[160];
        snprintf(s, sizeof s, "Part at %.3f, %.3f, %.3f m (Ctrl+K: isolate)", h->position.x, h->position.y, h->position.z);
        app_toast(a, s);
    }
}

static void viewer_command(app *a, int id)
{
    viewer *v = a->state;
    if (!v->loaded && id != CMD_OPEN) return;
    switch (id) {
    case CMD_OPEN: app_ask(a, viewer_open_cb); return;
    case CMD_ISOLATE:
        if (v->picked.id) {
            viewer_hide(a, v->g.root, v->picked);
            br_v3 lo, hi;
            if (br_node_bounds(a->e, v->picked, &lo, &hi)) {
                br_camera c = br_frame_box(br_view_get_camera(a->e, a->view), lo, hi, (float)a->w / (float)a->h);
                br_view_set_camera(a->e, a->view, &c, 0.6f);
            }
        } else {
            app_toast(a, "Click a part first");
        }
        return;
    case CMD_SHOWALL:
        viewer_hide(a, v->g.root, (br_node){0});
        viewer_select(a, v, v->picked);
        viewer_frame_model(a, v, 0.6f);
        return;
    case CMD_SECTION: v->section = !v->section; viewer_apply_section(a, v); return;
    case CMD_SECTION_FWD: v->cut = v->cut < 0.95f ? v->cut + 0.05f : 1; v->section = 1; viewer_apply_section(a, v); return;
    case CMD_SECTION_BACK: v->cut = v->cut > 0.05f ? v->cut - 0.05f : 0; v->section = 1; viewer_apply_section(a, v); return;
    case CMD_FRAME: viewer_frame_model(a, v, 0.6f); return;
    case CMD_TURNTABLE: {
        // a slow orbit as a camera path: the engine animates it
        br_camera c = br_view_get_camera(a->e, a->view), k[9];
        float t[9];
        for (int i = 0; i < 9; i++) {
            k[i] = br_orbit(c, (float)i * 0.785398f, 0, 1);
            t[i] = (float)i * 3;
        }
        br_view_camera_path(a->e, a->view, k, t, 9, a->now, 1);
        return;
    }
    }
}

static demo const demo_viewer = {
    .name = "viewer", .title = "CAD and glTF viewer",
    .blurb = "Open any .gltf/.glb, orbit, pick parts, isolate them, cut a section",
    .init = viewer_init, .pick = viewer_pick, .command = viewer_command,
    .commands = {{"Open a model (.gltf, .glb)", CMD_OPEN}, {"Isolate the selected part", CMD_ISOLATE},
                 {"Show all parts", CMD_SHOWALL}, {"Section: on or off", CMD_SECTION},
                 {"Section: move the plane forward", CMD_SECTION_FWD}, {"Section: move the plane back", CMD_SECTION_BACK},
                 {"Camera: frame the model", CMD_FRAME}, {"Camera: turntable", CMD_TURNTABLE}},
};

#ifndef BR_LAUNCHER
int main(int argc, char **argv)
{
    // a model path first, then the usual options
    if (argc > 1 && argv[1][0] != '-') {
        viewer_arg = argv[1];
        argv[1] = argv[0];
        argv++;
        argc--;
    }
    demo const *d[] = {&demo_viewer};
    return app_main(d, 1, argc, argv);
}
#endif
