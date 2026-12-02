// hello_cube.c: the smallest brayer program with a window. A cube that
// turns: the program states the motion once, and brayer animates it.
//   cc -std=c99 -O2 hello_cube.c $(pkg-config --cflags --libs sdl3) -lm -ldl -lpthread
#define BRAYER_IMPLEMENTATION
#include "../brayer.h"
#include <SDL3/SDL.h>

static br_glfn proc(void *ctx, char const *name) { (void)ctx; return (br_glfn)SDL_GL_GetProcAddress(name); }

int main(void)
{
    SDL_Init(SDL_INIT_VIDEO);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 5);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_Window *win = SDL_CreateWindow("hello cube", 960, 600, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
    SDL_GL_CreateContext(win);
    SDL_GL_SetSwapInterval(1);

    static char memory[16 << 20];   // brayer's working memory: one arena
    br_arena arena = {.beg = memory, .end = memory + sizeof memory};
    br_engine *e = br_new(&arena, 0, &(br_host){.glproc = proc});
    br_node cube = br_node_make(e, &(br_nodedesc){
        .mesh = br_box(e, (br_v3){1, 1, 1}),
        .mat = br_mat_make(e, &(br_matdesc){.color = br_rgb(0xe8853a), .roughness = 0.4f}),
        .position = {0, 0.5f, 0}});
    br_light_make(e, &(br_lightdesc){.kind = BR_SUN, .direction = {-0.4f, -1, -0.3f}, .color = {1, 1, 1},
                                     .intensity = 3, .shadows = 1});
    br_env_set(e, &(br_envdesc){.kind = BR_ENV_SKY});
    // stated once: turn at half a turn every ten seconds, forever
    br_move(e, cube, BR_ROT, &(br_motion){.kind = BR_RATE, .rate = {0, 0.314f, 0}});

    int w, h;
    SDL_GetWindowSizeInPixels(win, &w, &h);
    br_view view = br_view_make(e, &(br_viewdesc){.width = w, .height = h, .features = BR_SHADOWS | BR_SKY | BR_GRID,
                                                   .to_framebuffer = 1});
    br_view_set_camera(e, view, &(br_camera){.position = {2.5f, 2, 3}, .target = {0, 0.5f, 0}, .fov = 0.9f}, 0);

    for (int quit = 0; !quit;) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) quit = 1;
            if (ev.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
                br_view_set(e, view, &(br_viewdesc){.width = ev.window.data1, .height = ev.window.data2,
                                                     .features = BR_SHADOWS | BR_SKY | BR_GRID, .to_framebuffer = 1});
        }
        br_update(e, SDL_GetTicks() / 1000.0);
        if (br_draw(e, view)) SDL_GL_SwapWindow(win);
    }
    br_free(e);
    SDL_Quit();
    return 0;
}
