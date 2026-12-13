// shaders.c: material code, three ways. Each is a few lines of GLSL that
// brayer compiles into its own shaders (br_shader_make):
//
//   toon    shading in three flat tones with an inked edge, lit by the
//           sun and its shadows (br_sun_dir, br_sun_shadow)
//   alarm   a red glow pulsing twice a second (br_time, emissive, bloom)
//   flow    stripes running along a pipe, for what flows inside (uv.y
//           runs along a cylinder; br_params set the stripes and speed)
//
// Code that calls br_time() keeps the view drawing while it is shown.
//   cc -std=c99 -O2 shaders.c $(pkg-config --cflags --libs sdl3) -lm -ldl -lpthread
//   ./a.out                 a window
//   ./a.out --png out.png   no window: one picture
#define BRAYER_IMPLEMENTATION
#define BRAYER_SDL
#include "../brayer.h"
#include <string.h>

static char const toon_code[] =
    "void br_surface(inout br_surf s)\n"
    "{\n"
    "    float l = max(dot(s.normal, br_sun_dir()), 0.0) * br_sun_shadow(s.world, s.normal);\n"
    "    float tone = l > 0.45 ? 1.0 : l > 0.05 ? 0.72 : 0.48;            // lit, half, shade\n"
    "    float edge = 1.0 - smoothstep(0.2, 0.3, dot(s.normal, s.view));  // ink at the outline\n"
    "    s.color.rgb = mix(s.color.rgb * tone, vec3(0.03), edge);\n"
    "    s.unlit = true;                                                  // the color is final\n"
    "}\n";

// br_params[0]: the glow's color (rgb) and pulses a second (w)
static char const alarm_code[] =
    "void br_surface(inout br_surf s)\n"
    "{\n"
    "    float k = 0.5 - 0.5 * cos(6.2831853 * br_params[0].w * br_time());\n"
    "    s.emissive += br_params[0].rgb * k * k;\n"
    "}\n";

// br_params[0]: x stripes along the pipe, y stripes a second (the sign is
// the way it flows); br_params[1]: the stripes' color (rgb), glow (w)
static char const flow_code[] =
    "void br_surface(inout br_surf s)\n"
    "{\n"
    "    float f = s.uv.y * br_params[0].x + br_time() * br_params[0].y;\n"
    "    float w = fwidth(f) + 1e-4;              // a pixel, in stripes: no shimmer\n"
    "    float x = fract(f);\n"
    "    float on = smoothstep(0.0, w, x) - smoothstep(0.35, 0.35 + w, x);\n"
    "    s.color.rgb = mix(s.color.rgb, br_params[1].rgb, on);\n"
    "    s.emissive += br_params[1].rgb * br_params[1].w * on;\n"
    "}\n";

int main(int argc, char **argv)
{
    char const *png = argc == 3 && !strcmp(argv[1], "--png") ? argv[2] : 0;
    br_engine *e = br_start(png ? 0 : "brayer shaders", 1280, 720);
    if (!e) return 1;
    br_shader sh_toon = br_shader_make(e, BR_S(toon_code), BR_S(""));
    br_shader sh_alarm = br_shader_make(e, BR_S(alarm_code), BR_S(""));
    br_shader sh_flow = br_shader_make(e, BR_S(flow_code), BR_S(""));
    br_add(e, br_plane(e, 14, 10), br_paint(e, 0x9a9c9e, 0.85f, 0), (br_v3){0, 0, 0});

    // toon: a few shapes in flat tones
    br_mat red = br_mat_make(e, &(br_matdesc){.color = br_rgb(0xe0533d), .shader = sh_toon});
    br_mat teal = br_mat_make(e, &(br_matdesc){.color = br_rgb(0x2fa39a), .shader = sh_toon});
    br_add(e, br_sphere(e, 0.55f, 0), red, (br_v3){-3.4f, 0.55f, 0.6f});
    br_spin(e, br_add(e, br_torus(e, 0.45f, 0.15f, 0), teal, (br_v3){-2.2f, 0.75f, -0.3f}), (br_v3){0.6f, 0.9f, 0});
    br_add(e, br_cone(e, 0.4f, 1.0f, 0), teal, (br_v3){-3.3f, 0, -0.9f});

    // alarm: a motor whose housing glows red, pulsing
    br_mat steel = br_paint(e, 0xc2c6ca, 0.4f, 1);
    br_mat tripped = br_mat_make(e, &(br_matdesc){.color = br_rgb(0x6a2a24), .roughness = 0.5f,
                                                  .shader = sh_alarm, .params = {{1.6f, 0.1f, 0.05f, 2}}});
    br_node_make(e, &(br_nodedesc){.mesh = br_cylinder(e, 0.38f, 0.9f, 0), .mat = tripped,
        .position = {-0.45f, 0.68f, 0.4f}, .rotation = br_axis_angle((br_v3){0, 0, 1}, 1.5707963f)});
    br_add(e, br_box(e, (br_v3){1.1f, 0.3f, 0.7f}), steel, (br_v3){-0.9f, 0.15f, 0.4f});

    // flow: two pipes, water one way and steam the other
    br_mat water = br_mat_make(e, &(br_matdesc){.color = br_rgb(0x8f979e), .roughness = 0.35f, .metallic = 1,
                                                .shader = sh_flow, .params = {{9, 1.5f}, {0.10f, 0.45f, 1.0f, 0.6f}}});
    br_mat steam = br_mat_make(e, &(br_matdesc){.color = br_rgb(0x8f979e), .roughness = 0.35f, .metallic = 1,
                                                .shader = sh_flow, .params = {{9, -1.0f}, {1.0f, 0.75f, 0.2f, 0.4f}}});
    br_quat across = br_axis_angle((br_v3){0, 0, 1}, -1.5707963f);   // lying along +x
    br_node_make(e, &(br_nodedesc){.mesh = br_cylinder(e, 0.12f, 2.4f, 0), .mat = water, .position = {0.6f, 0.4f, -0.6f}, .rotation = across});
    br_node_make(e, &(br_nodedesc){.mesh = br_cylinder(e, 0.12f, 2.4f, 0), .mat = steam, .position = {0.6f, 0.9f, -1.0f}, .rotation = across});
    br_add(e, br_cylinder(e, 0.6f, 1.5f, 0), br_paint(e, 0xe4e1da, 0.35f, 0), (br_v3){3.55f, 0, -0.8f});   // a tank

    br_sun(e, (br_v3){-0.5f, -1, -0.6f});
    br_look(e, (br_v3){0.1f, 2.4f, 5.0f}, (br_v3){0, 0.45f, -0.2f});
    int ok = 1;
    if (png) ok = br_snap(e, png, 0.3);
    else while (br_frame(e)) {}
    br_end(e);
    return !ok;
}
