// plant.c: an industrial HMI. A packing line: a filler, a conveyor with
// cartons, a wrapper, three tanks filling and draining, two motors, pipes
// and panels, each labelled with its live state. The program states
// motion once (rollers turning, cartons travelling, levels rising) and
// brayer animates it; when the line stops, nothing moves and nothing is
// drawn: the idle cost is near zero. Motor M2 trips after a few seconds:
// its alarm is an outline and a pulsing tint; acknowledge it from the
// command palette, or click equipment to see what it is.
#include "common/app.h"

enum { EQ_NONE, EQ_FILLER, EQ_CONVEYOR, EQ_WRAPPER, EQ_TANK1, EQ_TANK2, EQ_TANK3, EQ_M1, EQ_M2, EQ_PANEL, EQ_N };
static char const *const plant_names[EQ_N] = {
    "", "Filler F1", "Conveyor C1", "Wrapper W1", "Tank T1", "Tank T2", "Tank T3", "Motor M1", "Motor M2", "Panel P1",
};

enum { PLANT_CARTONS = 10, PLANT_ROLLERS = 36 };
enum { CMD_STOP = 1, CMD_START, CMD_TRIP, CMD_ACK };

typedef struct {
    br_node carton[PLANT_CARTONS], roller[PLANT_ROLLERS], fan[2], motor[2], level[3];
    br_v3 at[EQ_N];         // where each label goes
    int running, alarm, alarm_acked, tripped_once;
    double level_start;
} plant;

static float const plant_speed = 0.5f;   // metres a second
static float const plant_x0 = -5.5f, plant_x1 = 5.5f, plant_top = 0.86f;

static br_mat plant_mat(app *a, uint32_t rgb, float metal, float rough)
{
    return app_mat(a, rgb, metal, rough);
}

static br_node plant_box(app *a, br_node parent, br_v3 size, br_v3 pos, br_mat m, uint32_t user)
{
    return br_node_make(a->e, &(br_nodedesc){.parent = parent, .mesh = br_box(a->e, size), .mat = m, .position = pos,
                                              .user = user});
}

// The cartons travel the belt, from inside the filler to inside the
// wrapper, so the jump back at the end of each loop is out of sight.
static void plant_cartons_go(app *a, plant *p, float blend)
{
    float len = (plant_x1 - plant_x0) / plant_speed;
    for (int i = 0; i < PLANT_CARTONS; i++) {
        br_v4 now = br_shown(a->e, p->carton[i], BR_POS);
        float t[2] = {0, len};
        float v[8] = {plant_x0, now.y, now.z, 0, plant_x1, now.y, now.z, 0};
        // continue from where it stands: the path started (x - x0)/speed ago
        double start = a->now - (now.x - plant_x0) / plant_speed;
        br_move(a->e, p->carton[i], BR_POS, &(br_motion){.kind = BR_PATH, .start = start, .times = t, .values = v,
                                                        .nkeys = 2, .loop = 1, .blend = blend});
    }
}

static void plant_motors(app *a, plant *p, int which, int on)
{
    br_node f = p->fan[which];
    if (on) {
        br_v4 r = br_shown(a->e, f, BR_ROT);
        br_move(a->e, f, BR_ROT, &(br_motion){.kind = BR_RATE, .start = a->now, .from = r, .rate = {0, 0, 9, 0}, .blend = 2});
    } else {
        // spins down over two seconds: the blend carries the speed away smoothly
        br_move(a->e, f, BR_ROT, &(br_motion){.kind = BR_HOLD, .start = a->now, .to = br_shown(a->e, f, BR_ROT), .blend = 2});
    }
}

static void plant_line(app *a, plant *p, int on)
{
    p->running = on;
    for (int i = 0; i < PLANT_ROLLERS; i++) {
        br_node r = p->roller[i];
        if (on) {
            br_v4 q = br_shown(a->e, r, BR_ROT);
            br_move(a->e, r, BR_ROT, &(br_motion){.kind = BR_RATE, .start = a->now, .from = q,
                                                  .rate = {0, -plant_speed / 0.045f, 0, 0}, .blend = 1.5f});
        } else {
            br_move(a->e, r, BR_ROT, &(br_motion){.kind = BR_HOLD, .start = a->now, .to = br_shown(a->e, r, BR_ROT), .blend = 1.5f});
        }
    }
    if (on) plant_cartons_go(a, p, 1.5f);
    else
        for (int i = 0; i < PLANT_CARTONS; i++)
            br_move(a->e, p->carton[i], BR_POS, &(br_motion){.kind = BR_HOLD, .start = a->now,
                                                             .to = br_shown(a->e, p->carton[i], BR_POS), .blend = 1.5f});
    plant_motors(a, p, 0, on);
    plant_motors(a, p, 1, on && !p->alarm);
    for (int i = 0; i < 3; i++) {
        br_node l = p->level[i];
        if (on) {
            br_move(a->e, l, BR_SCALE, &(br_motion){.kind = BR_WAVE, .start = a->now - 9.0 * i, .from = {1, 0.55f, 1, 0},
                                                    .amp = {0, 0.35f, 0, 0}, .period = 40 + 7 * i, .blend = 2});
        } else {
            br_move(a->e, l, BR_SCALE, &(br_motion){.kind = BR_HOLD, .start = a->now, .to = br_shown(a->e, l, BR_SCALE), .blend = 1});
        }
    }
}

static void plant_set_alarm(app *a, plant *p, int on)
{
    br_node m = p->motor[1];
    p->alarm = on;
    p->alarm_acked = 0;
    br_node_set_flags(a->e, m, on ? BR_OUTLINE1 : 0);
    if (on) {
        br_move(a->e, m, BR_TINT, &(br_motion){.kind = BR_WAVE, .start = a->now, .from = {1, 0.55f, 0.5f, 1},
                                               .amp = {0, -0.45f, -0.45f, 0}, .period = 1.2f});
        app_toast(a, "ALARM: Motor M2 overload trip");
    } else {
        br_move(a->e, m, BR_TINT, &(br_motion){.kind = BR_TWEEN, .start = a->now, .to = {1, 1, 1, 1}, .duration = 0.5f});
    }
    plant_motors(a, p, 1, p->running && !on);
}

static void plant_init(app *a)
{
    br_engine *e = a->e;
    plant *p = a->state = calloc(1, sizeof *p);
    // light: the foundry for reflections and fill, a sun through the roof
    app_hdr_env(a, "industrial_workshop_foundry", 0.4f, 0.0f, 0.0f);
    br_light_make(e, &(br_lightdesc){.kind = BR_SUN, .direction = {0.75f, -0.9f, -0.4f}, .color = {1, 0.96f, 0.9f},
                                     .intensity = 3.2f, .shadows = 1});
    // an epoxy floor with walkway lines
    br_node_make(e, &(br_nodedesc){.mesh = br_plane(e, 40, 24), .mat = app_mat(a, 0x6c7a80, 0, 0.45f), .flags = BR_NO_PICK});
    br_mat paint = app_mat(a, 0xe0b020, 0, 0.5f);
    for (int s = -1; s <= 1; s += 2)
        br_node_make(e, &(br_nodedesc){.mesh = br_box(e, (br_v3){16, 0.004f, 0.1f}), .mat = paint, .position = {0, 0.002f, s * 1.75f},
                                        .flags = BR_NO_PICK});

    br_mat steel = plant_mat(a, 0x8a9096, 1, 0.35f), frame = plant_mat(a, 0x3a5f8a, 0.2f, 0.45f);
    br_mat belt = plant_mat(a, 0x1c1d1f, 0, 0.8f), yellow = plant_mat(a, 0xe0b020, 0.1f, 0.4f);
    br_mat white = plant_mat(a, 0xd8dadc, 0.1f, 0.35f), carton = plant_mat(a, 0xa87c4f, 0, 0.85f);
    br_mat green = plant_mat(a, 0x2f7d4a, 0.2f, 0.5f), dark = plant_mat(a, 0x2a2d31, 0.4f, 0.5f);

    // the conveyor: a frame on legs, rollers under a belt
    br_node c = br_node_make(e, &(br_nodedesc){.user = EQ_CONVEYOR});
    plant_box(a, c, (br_v3){9.2f, 0.12f, 0.08f}, (br_v3){0, plant_top - 0.12f, 0.42f}, frame, EQ_CONVEYOR);
    plant_box(a, c, (br_v3){9.2f, 0.12f, 0.08f}, (br_v3){0, plant_top - 0.12f, -0.42f}, frame, EQ_CONVEYOR);
    for (int i = 0; i < 7; i++)
        for (int s = -1; s <= 1; s += 2)
            plant_box(a, c, (br_v3){0.07f, plant_top - 0.15f, 0.07f}, (br_v3){-4.3f + i * 1.43f, (plant_top - 0.15f) / 2, s * 0.42f},
                      steel, EQ_CONVEYOR);
    br_mesh rmesh = br_cylinder(e, 0.045f, 0.76f, 20);
    for (int i = 0; i < PLANT_ROLLERS; i++) {
        // a holder lays the roller along z; the roller turns about its own axis
        br_node h = br_node_make(e, &(br_nodedesc){.parent = c, .position = {-4.5f + i * 0.257f, plant_top - 0.075f, -0.38f},
                                                    .rotation = br_axis_angle((br_v3){1, 0, 0}, 1.5707963f)});
        p->roller[i] = br_node_make(e, &(br_nodedesc){.parent = h, .mesh = rmesh, .mat = steel, .user = EQ_CONVEYOR});
    }
    plant_box(a, c, (br_v3){9.2f, 0.012f, 0.74f}, (br_v3){0, plant_top - 0.024f, 0}, belt, EQ_CONVEYOR);
    p->at[EQ_CONVEYOR] = (br_v3){0.5f, plant_top + 0.6f, 0};

    // the machines at either end
    br_node f = plant_box(a, (br_node){0}, (br_v3){2.0f, 2.1f, 1.6f}, (br_v3){-5.6f, 1.05f, 0}, white, EQ_FILLER);
    plant_box(a, f, (br_v3){2.02f, 0.25f, 1.62f}, (br_v3){0, 0.9f, 0}, green, EQ_FILLER);
    plant_box(a, f, (br_v3){0.6f, 0.4f, 0.02f}, (br_v3){0.3f, 0.1f, 0.81f}, dark, EQ_FILLER);
    for (int i = 0; i < 3; i++)
        br_node_make(e, &(br_nodedesc){.parent = f, .mesh = br_cylinder(e, 0.08f, 0.6f, 24), .mat = steel,
                                        .position = {-0.5f + i * 0.35f, 1.05f, 0}, .user = EQ_FILLER});
    p->at[EQ_FILLER] = (br_v3){-5.6f, 2.55f, 0};
    br_node w = plant_box(a, (br_node){0}, (br_v3){2.0f, 1.8f, 1.6f}, (br_v3){5.6f, 0.9f, 0}, white, EQ_WRAPPER);
    plant_box(a, w, (br_v3){2.02f, 0.25f, 1.62f}, (br_v3){0, 0.75f, 0}, yellow, EQ_WRAPPER);
    plant_box(a, w, (br_v3){0.5f, 0.35f, 0.02f}, (br_v3){-0.4f, 0.05f, 0.81f}, dark, EQ_WRAPPER);
    p->at[EQ_WRAPPER] = (br_v3){5.6f, 2.2f, 0};

    // cartons, spaced along the belt
    br_mesh cm = br_box(e, (br_v3){0.42f, 0.32f, 0.36f});
    for (int i = 0; i < PLANT_CARTONS; i++) {
        float x = plant_x0 + (plant_x1 - plant_x0) * (float)i / PLANT_CARTONS;
        p->carton[i] = br_node_make(e, &(br_nodedesc){.mesh = cm, .mat = carton, .position = {x, plant_top + 0.16f, 0},
                                                       .user = EQ_CONVEYOR});
    }

    // motors driving the line: a body and a fan cowl that turns
    for (int m = 0; m < 2; m++) {
        float x = m ? 2.2f : -2.4f;
        br_node base = plant_box(a, (br_node){0}, (br_v3){0.6f, 0.36f, 0.5f}, (br_v3){x, 0.18f, 1.0f}, dark, EQ_M1 + m);
        p->motor[m] = br_node_make(e, &(br_nodedesc){.parent = base, .mesh = br_cylinder(e, 0.2f, 0.5f, 32), .mat = frame,
                                                      .position = {0, 0.4f, -0.25f},
                                                      .rotation = br_axis_angle((br_v3){1, 0, 0}, 1.5707963f),
                                                      .user = EQ_M1 + m});
        // the fan, at the motor's back end, turning about the motor's axis
        p->fan[m] = br_node_make(e, &(br_nodedesc){.parent = base, .position = {0, 0.4f, 0.28f}, .user = EQ_M1 + m});
        for (int b = 0; b < 4; b++)
            br_node_make(e, &(br_nodedesc){.parent = p->fan[m], .mesh = br_box(e, (br_v3){0.34f, 0.05f, 0.02f}), .mat = yellow,
                                            .rotation = br_axis_angle((br_v3){0, 0, 1}, b * 0.785f), .user = EQ_M1 + m});
        p->at[EQ_M1 + m] = (br_v3){x, 1.05f, 1.0f};
    }

    // tanks: a glass-like shell, and the liquid level inside
    br_mat shell = br_mat_make(e, &(br_matdesc){.color = {0.75f, 0.8f, 0.85f, 0.28f}, .alpha = BR_BLEND, .roughness = 0.08f,
                                                 .flags = BR_MAT_DOUBLE_SIDED | BR_MAT_NO_SHADOW});
    br_mat liquid[3] = {plant_mat(a, 0x2f8fd0, 0, 0.15f), plant_mat(a, 0xd07a2f, 0, 0.15f), plant_mat(a, 0x52b050, 0, 0.15f)};
    for (int t = 0; t < 3; t++) {
        float x = -3.2f + t * 2.0f, z = -2.6f;
        br_node base = br_node_make(e, &(br_nodedesc){.position = {x, 0, z}, .user = EQ_TANK1 + t});
        br_node_make(e, &(br_nodedesc){.parent = base, .mesh = br_cylinder(e, 0.72f, 0.3f, 48), .mat = steel, .user = EQ_TANK1 + t});
        br_node_make(e, &(br_nodedesc){.parent = base, .mesh = br_cylinder(e, 0.7f, 2.4f, 48), .mat = shell, .position = {0, 0.3f, 0},
                                        .user = EQ_TANK1 + t});
        br_node_make(e, &(br_nodedesc){.parent = base, .mesh = br_cylinder(e, 0.72f, 0.12f, 48), .mat = steel,
                                        .position = {0, 2.7f, 0}, .user = EQ_TANK1 + t});
        p->level[t] = br_node_make(e, &(br_nodedesc){.parent = base, .mesh = br_cylinder(e, 0.66f, 2.36f, 48), .mat = liquid[t],
                                                      .position = {0, 0.31f, 0}, .scale = {1, 0.55f, 1}, .user = EQ_TANK1 + t});
        p->at[EQ_TANK1 + t] = (br_v3){x, 3.2f, z};
    }
    // the back wall, pipes and a panel (Poly Haven models) behind the tanks
    br_mat wall = app_mat(a, 0xb4bec6, 0, 0.8f);
    br_node_make(e, &(br_nodedesc){.mesh = br_box(e, (br_v3){18, 4.5f, 0.3f}), .mat = wall, .position = {0, 2.25f, -4.25f},
                                    .flags = BR_NO_PICK});
    br_node_make(e, &(br_nodedesc){.mesh = br_box(e, (br_v3){18, 0.9f, 0.32f}), .mat = plant_mat(a, 0x3a5f8a, 0, 0.6f),
                                    .position = {0, 0.45f, -4.24f}, .flags = BR_NO_PICK});
    app_model(a, "modular_industrial_pipes_01", (br_v3){-1.2f, 1.0f, -3.6f}, 0, 1.3f);
    app_model(a, "modular_industrial_pipes_01", (br_v3){0.8f, 1.0f, -3.6f}, 0, 1.3f);
    br_node pb = app_model(a, "power_box_01", (br_v3){3.4f, 1.45f, -3.85f}, 0, 1.6f);
    if (pb.id) br_node_set(e, pb, &(br_nodedesc){.position = {3.4f, 1.45f, -3.85f}, .scale = {1.6f, 1.6f, 1.6f}, .user = EQ_PANEL});
    p->at[EQ_PANEL] = (br_v3){3.4f, 2.6f, -3.6f};
    app_model(a, "Barrel_02", (br_v3){4.4f, 0, -2.4f}, 0.3f, 1);
    app_model(a, "Barrel_02", (br_v3){4.95f, 0, -2.2f}, 1.9f, 1);
    app_model(a, "Barrel_01", (br_v3){4.6f, 0, -1.7f}, 0.7f, 1);

    a->vd = (br_viewdesc){.features = BR_SHADOWS | BR_OUTLINE | BR_SKY | BR_AO, .exposure = 1.0f,
                          .outline_colors = {{1, 0.12f, 0.08f, 1}, {0.2f, 0.7f, 1, 1}}, .outline_width = 3,
                          .ao_radius = 0.5f, .shadow_distance = 30};
    br_view_set_camera(e, a->view, &(br_camera){.position = {5.6f, 5.2f, 8.4f}, .target = {-0.2f, 0.9f, -0.8f}, .fov = 0.72f}, 0);
    plant_line(a, p, 1);
}

static void plant_frame(app *a, double now)
{
    plant *p = a->state;
    // the alarm, as a PLC would raise it: M2 trips four seconds in
    if (!p->tripped_once && now > 4) {
        p->tripped_once = 1;
        plant_set_alarm(a, p, 1);
    }
}

static void plant_labels(app *a)
{
    plant *p = a->state;
    br_v4 ok = {0.25f, 0.85f, 0.4f, 1}, idle = {0.6f, 0.6f, 0.6f, 1}, bad = {1, 0.15f, 0.1f, 1};
    char s[96];
    snprintf(s, sizeof s, "Filler F1  %s", p->running ? "running  22 /min" : "stopped");
    app_label(a, p->at[EQ_FILLER], s, p->running ? ok : idle);
    snprintf(s, sizeof s, "Conveyor C1  %.2f m/s", p->running ? plant_speed : 0.0);
    app_label(a, p->at[EQ_CONVEYOR], s, p->running ? ok : idle);
    snprintf(s, sizeof s, "Wrapper W1  %s", p->running ? "running" : "stopped");
    app_label(a, p->at[EQ_WRAPPER], s, p->running ? ok : idle);
    for (int t = 0; t < 3; t++) {
        // the level as drawn: the label reads the same motion the picture shows
        float lv = br_shown(a->e, p->level[t], BR_SCALE).y;
        snprintf(s, sizeof s, "Tank T%d  %3.0f %%", t + 1, lv * 100);
        app_label(a, p->at[EQ_TANK1 + t], s, ok);
    }
    snprintf(s, sizeof s, "Motor M1  %s", p->running ? "1450 rpm  11 A" : "off");
    app_label(a, p->at[EQ_M1], s, p->running ? ok : idle);
    if (p->alarm) snprintf(s, sizeof s, "Motor M2  OVERLOAD TRIP%s", p->alarm_acked ? " (acknowledged)" : "");
    else snprintf(s, sizeof s, "Motor M2  %s", p->running ? "1450 rpm  12 A" : "off");
    app_label(a, p->at[EQ_M2], s, p->alarm ? bad : p->running ? ok : idle);
    app_label(a, p->at[EQ_PANEL], "Panel P1  480 V", ok);
}

static void plant_pick(app *a, br_hit const *h, int hit)
{
    plant *p = a->state;
    char s[128];
    if (!hit || h->user == EQ_NONE || h->user >= EQ_N) return;
    snprintf(s, sizeof s, "%s%s", plant_names[h->user], h->user == EQ_M2 && p->alarm ? ": overload trip, see the palette" : "");
    app_toast(a, s);
}

static void plant_command(app *a, int id)
{
    plant *p = a->state;
    switch (id) {
    case CMD_STOP: if (p->running) plant_line(a, p, 0); break;
    case CMD_START: if (!p->running) plant_line(a, p, 1); break;
    case CMD_TRIP: plant_set_alarm(a, p, 1); break;
    case CMD_ACK:
        if (p->alarm) plant_set_alarm(a, p, 0);
        break;
    }
    br_touch(a->e);   // the labels changed
}

static demo const demo_plant = {
    .name = "plant", .title = "Plant HMI: packing line",
    .blurb = "Live equipment states as stated motion, labels, an alarm with an outline; idle costs nothing",
    .init = plant_init, .frame = plant_frame, .labels = plant_labels, .pick = plant_pick, .command = plant_command,
    .commands = {{"Line: stop (motion settles, then nothing is drawn)", CMD_STOP}, {"Line: start", CMD_START},
                 {"Alarm: trip motor M2", CMD_TRIP}, {"Alarm: acknowledge and reset", CMD_ACK}},
};

#ifndef BR_LAUNCHER
int main(int argc, char **argv)
{
    demo const *d[] = {&demo_plant};
    return app_main(d, 1, argc, argv);
}
#endif
