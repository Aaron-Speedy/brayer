// launcher.c: every demo in one program. Ctrl+K opens the command palette:
// switch demos, turn each of brayer's features on and off, change
// anti-aliasing, render scale and tone mapping, and run each demo's own
// commands. The stats overlay (Ctrl+H) shows CPU and GPU cost per frame.
//   brayer-demos [--demo name] [--shot out.png | --video out.mp4 | --bench] ...
#define BR_LAUNCHER
#include "stilllife.c"
#include "plant.c"
#include "viewer.c"
#include "showroom.c"
#include "alley.c"
#include "stress.c"
#include "plot.c"

int main(int argc, char **argv)
{
    demo const *all[] = {&demo_stilllife, &demo_plant, &demo_viewer, &demo_showroom, &demo_alley, &demo_stress, &demo_plot};
    return app_main(all, (int)(sizeof all / sizeof *all), argc, argv);
}
