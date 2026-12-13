// hello_cube.c: the smallest brayer program with a window. A cube that
// turns: the program states the motion once, and brayer animates it.
//   cc -std=c99 -O2 hello_cube.c $(pkg-config --cflags --libs sdl3) -lm -ldl -lpthread
#define BRAYER_IMPLEMENTATION
#define BRAYER_SDL                 // br_start opens a window through SDL3
#include "../brayer.h"

int main(void)
{
    br_engine *e = br_start("hello cube", 960, 600);
    if (!e) return 1;
    br_node cube = br_add(e, br_box(e, (br_v3){1, 1, 1}), br_paint(e, 0xe8853a, 0.4f, 0), (br_v3){0, 0.5f, 0});
    br_add(e, br_plane(e, 8, 8), br_paint(e, 0x9aa0a6, 0.8f, 0), (br_v3){0, 0, 0});
    br_spin(e, cube, (br_v3){0, 0.314f, 0});   // half a turn every ten seconds
    br_sun(e, (br_v3){-0.4f, -1, -0.3f});
    br_look(e, (br_v3){2.5f, 2, 3}, (br_v3){0, 0.5f, 0});
    while (br_frame(e)) {}                     // drag to turn, wheel to zoom, Esc to quit
    br_end(e);
    return 0;
}
