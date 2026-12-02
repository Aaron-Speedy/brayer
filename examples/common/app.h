// app.h: the small framework the brayer examples share. Not part of brayer:
// windowing (SDL3), input, a Ctrl+K command palette, a stats overlay, text,
// HDR and glTF loading, and offscreen rendering of screenshots, videos and
// benchmarks. A demo fills a `demo` struct; app_main runs it.
//
// Modes (no window is ever opened in the offscreen ones):
//   prog                          a window (SDL3, OpenGL 4.5)
//   prog --shot out.png [--size 1920x1080] [--at seconds]
//   prog --video out.mp4 [--size WxH] [--seconds S] [--fps F]  (ffmpeg)
//   prog --bench [--size WxH] [--frames N]
// Keys in the window: Ctrl+K command palette, Ctrl+Q quit, Ctrl+S
// screenshot, Ctrl+H stats, Ctrl+R reset camera, F11 fullscreen; mouse:
// left drag orbits, right drag pans, wheel zooms, click picks.
#ifndef APP_H
#define APP_H

#define BRAYER_IMPLEMENTATION
#define BRAYER_HOSTED
#include "../../brayer.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ctype.h>
#include <time.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "../third_party/stb_image.h"
#define STB_TRUETYPE_IMPLEMENTATION
#include "../third_party/stb_truetype.h"

#define APP_PI 3.14159265358979323846

#ifndef APP_ASSETS
#define APP_ASSETS "examples/assets"
#endif

typedef struct app app;
typedef struct {
    char const *name;
    int id;
} app_cmd;

typedef struct demo {
    char const *name;         // for --demo and the launcher
    char const *title;
    char const *blurb;        // one line, shown in the launcher
    void (*init)(app *);      // build the scene; set a->vd and the camera
    void (*frame)(app *, double now);   // optional: state changes, before br_update
    void (*labels)(app *);    // optional: 2D labels drawn into the picture
    void (*pick)(app *, br_hit const *, int hit);   // optional: a click
    void (*command)(app *, int id);                 // optional: its commands
    app_cmd commands[16];
    void (*shutdown)(app *);  // optional
} demo;

// --- text and 2D -------------------------------------------------------

typedef struct { float x, y, u, v; float r, g, b, a; float mode, pad[3]; } app_vtx;

typedef void (*app_fn)(void);
typedef struct { float x0, y0, x1, y1, xoff, yoff, adv; } app_glyph;
typedef struct {
    unsigned (*CreateShader)(unsigned);
    void (*ShaderSource)(unsigned, int, char const *const *, int const *);
    void (*CompileShader)(unsigned);
    unsigned (*CreateProgram)(void);
    void (*AttachShader)(unsigned, unsigned);
    void (*LinkProgram)(unsigned);
    void (*UseProgram)(unsigned);
    int (*GetUniformLocation)(unsigned, char const *);
    void (*ProgramUniform2f)(unsigned, int, float, float);
    void (*ProgramUniform1i)(unsigned, int, int);
    void (*CreateBuffers)(int, unsigned *);
    void (*NamedBufferData)(unsigned, ptrdiff_t, void const *, unsigned);
    void (*CreateVertexArrays)(int, unsigned *);
    void (*VertexArrayVertexBuffer)(unsigned, unsigned, unsigned, ptrdiff_t, int);
    void (*VertexArrayAttribFormat)(unsigned, unsigned, int, unsigned, unsigned char, unsigned);
    void (*VertexArrayAttribBinding)(unsigned, unsigned, unsigned);
    void (*EnableVertexArrayAttrib)(unsigned, unsigned);
    void (*BindVertexArray)(unsigned);
    void (*DrawArrays)(unsigned, int, int);
    void (*Enable)(unsigned);
    void (*Disable)(unsigned);
    void (*BlendFunc)(unsigned, unsigned);
    void (*Viewport)(int, int, int, int);
    void (*BindTextureUnit)(unsigned, unsigned);
    void (*CreateTextures)(unsigned, int, unsigned *);
    void (*TextureStorage2D)(unsigned, int, unsigned, int, int);
    void (*TextureSubImage2D)(unsigned, int, int, int, int, int, unsigned, unsigned, void const *);
    void (*TextureParameteri)(unsigned, unsigned, int);
    void (*PixelStorei)(unsigned, int);
    void (*CreateFramebuffers)(int, unsigned *);
    void (*NamedFramebufferTexture)(unsigned, unsigned, unsigned, int);
    void (*BindFramebuffer)(unsigned, unsigned);
    void (*BlitNamedFramebuffer)(unsigned, unsigned, int, int, int, int, int, int, int, int, unsigned, unsigned);
    void (*ClearColor)(float, float, float, float);
    void (*Clear)(unsigned);
} app_gl;

#define APP_MAXQ 16384
struct app {
    demo const *d;
    demo const *const *all;    // the launcher's demos (null: one demo)
    int nall;
    br_arena arena;
    br_engine *e;
    br_view view;
    br_viewdesc vd;            // the view's description; app_apply sends it
    br_camera home;            // Ctrl+R returns here
    double now, t0;
    int w, h;                  // output pixels
    int headless;
    SDL_Window *win;
    br_glproc glproc;
    app_gl gl;
    unsigned prog, vao, vbo, font_tex, read_fbo;
    // font: a signed distance field atlas
    app_glyph glyph[96];
    float font_px;             // the size the atlas was made at
    int have_font;
    app_vtx *q;
    int nq;
    // ui
    int hud, palette, sel, typing;  // typing: the palette asks for a path
    char filter[256], input[1024], toast[256];
    double toast_until;
    int need_present;
    float last_cpu_ms, last_gpu_ms;
    int drag, dragged;
    float mx, my;
    void *state;               // the demo's
    int quit;
    void (*on_input)(app *, char const *text);   // what typing feeds
};

static void app_gl_load(app *a)
{
#define L(n) do { br_glfn f_ = a->glproc(0, "gl" #n); memcpy(&a->gl.n, &f_, sizeof f_); } while (0)
    L(CreateShader); L(ShaderSource); L(CompileShader); L(CreateProgram); L(AttachShader); L(LinkProgram);
    L(UseProgram); L(GetUniformLocation); L(ProgramUniform2f); L(ProgramUniform1i); L(CreateBuffers);
    L(NamedBufferData); L(CreateVertexArrays); L(VertexArrayVertexBuffer); L(VertexArrayAttribFormat);
    L(VertexArrayAttribBinding); L(EnableVertexArrayAttrib); L(BindVertexArray); L(DrawArrays); L(Enable);
    L(Disable); L(BlendFunc); L(Viewport); L(BindTextureUnit); L(CreateTextures); L(TextureStorage2D);
    L(TextureSubImage2D); L(TextureParameteri); L(PixelStorei); L(CreateFramebuffers); L(NamedFramebufferTexture);
    L(BindFramebuffer); L(BlitNamedFramebuffer); L(ClearColor); L(Clear);
#undef L
}

static char const *app_vs =
    "#version 450\n"
    "layout(location=0) in vec2 p; layout(location=1) in vec2 uv; layout(location=2) in vec4 col; layout(location=3) in float mode;\n"
    "uniform vec2 u_size; out vec2 v_uv; out vec4 v_col; flat out float v_mode;\n"
    "void main() { v_uv = uv; v_col = col; v_mode = mode; gl_Position = vec4(p.x / u_size.x * 2.0 - 1.0, 1.0 - p.y / u_size.y * 2.0, 0.0, 1.0); }\n";
static char const *app_fs =
    "#version 450\n"
    "in vec2 v_uv; in vec4 v_col; flat in float v_mode; out vec4 o; layout(binding=0) uniform sampler2D u_font; uniform int u_encode;\n"
    "vec3 enc(vec3 c) { return mix(c * 12.92, 1.055 * pow(max(c, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c)); }\n"
    "void main() {\n"
    "  float a = v_col.a;\n"
    "  if (v_mode > 0.5) { float d = texture(u_font, v_uv).r; float w = max(fwidth(d), 1e-3) * 0.75; a *= smoothstep(0.5 - w, 0.5 + w, d); }\n"
    "  vec3 c = u_encode != 0 ? enc(v_col.rgb) : v_col.rgb;\n"
    "  o = vec4(c * a, a);\n"
    "}\n";

static unsigned app_shader(app *a, unsigned kind, char const *src)
{
    unsigned s = a->gl.CreateShader(kind);
    a->gl.ShaderSource(s, 1, &src, 0);
    a->gl.CompileShader(s);
    return s;
}

// The font: a system sans (fontconfig), as a signed distance field so text
// is crisp at any size. No font ships with the examples.
static void app_font(app *a)
{
    char path[1024] = "";
    FILE *p = popen("fc-match -f '%{file}' 'sans-serif:weight=medium' 2>/dev/null", "r");
    if (p) {
        if (!fgets(path, sizeof path, p)) path[0] = 0;
        pclose(p);
    }
    br_arena tmp = br_newarena(1 << 20);
    br_str ttf = path[0] ? br_readfile(&tmp, path) : (br_str){0, 0};
    if (!ttf.data) ttf = br_readfile(&tmp, "/usr/share/fonts/liberation/LiberationSans-Regular.ttf");
    stbtt_fontinfo fi;
    if (!ttf.data || !stbtt_InitFont(&fi, (unsigned char const *)ttf.data, 0)) {
        fprintf(stderr, "app: no font found; text is not drawn\n");
        br_freechain(&tmp);
        return;
    }
    enum { AW = 1024, AH = 512 };
    unsigned char *atlas = calloc(AW, AH);
    float px = 48;
    a->font_px = px;
    float scale = stbtt_ScaleForPixelHeight(&fi, px);
    int x = 2, y = 2, rowh = 0;
    for (int c = 32; c < 128; c++) {
        int w, h, xo, yo;
        unsigned char *sdf = stbtt_GetCodepointSDF(&fi, scale, c, 6, 128, 128.0f / 6, &w, &h, &xo, &yo);
        int adv, lsb;
        stbtt_GetCodepointHMetrics(&fi, c, &adv, &lsb);
        if (x + w + 2 > AW) { x = 2; y += rowh + 2; rowh = 0; }
        if (sdf && y + h < AH)
            for (int j = 0; j < h; j++) memcpy(atlas + (y + j) * AW + x, sdf + j * w, (size_t)w);
        a->glyph[c - 32].x0 = (float)x / AW;
        a->glyph[c - 32].y0 = (float)y / AH;
        a->glyph[c - 32].x1 = (float)(x + w) / AW;
        a->glyph[c - 32].y1 = (float)(y + h) / AH;
        a->glyph[c - 32].xoff = (float)xo;
        a->glyph[c - 32].yoff = (float)yo;
        a->glyph[c - 32].adv = adv * scale;
        x += w + 2;
        if (h > rowh) rowh = h;
        if (sdf) stbtt_FreeSDF(sdf, 0);
    }
    a->gl.CreateTextures(0x0DE1, 1, &a->font_tex);
    a->gl.TextureStorage2D(a->font_tex, 1, 0x8229, AW, AH);   // R8
    a->gl.PixelStorei(0x0CF5, 1);
    a->gl.TextureSubImage2D(a->font_tex, 0, 0, 0, AW, AH, 0x1903, 0x1401, atlas);
    a->gl.TextureParameteri(a->font_tex, 0x2801, 0x2601);
    a->gl.TextureParameteri(a->font_tex, 0x2800, 0x2601);
    free(atlas);
    br_freechain(&tmp);
    a->have_font = 1;
}

static void app_2d_init(app *a)
{
    app_gl_load(a);
    unsigned vs = app_shader(a, 0x8B31, app_vs), fs = app_shader(a, 0x8B30, app_fs);
    a->prog = a->gl.CreateProgram();
    a->gl.AttachShader(a->prog, vs);
    a->gl.AttachShader(a->prog, fs);
    a->gl.LinkProgram(a->prog);
    a->gl.CreateBuffers(1, &a->vbo);
    a->gl.CreateVertexArrays(1, &a->vao);
    a->gl.VertexArrayVertexBuffer(a->vao, 0, a->vbo, 0, (int)sizeof(app_vtx));
    unsigned off[4] = {0, 8, 16, 32}, n[4] = {2, 2, 4, 1};
    for (unsigned i = 0; i < 4; i++) {
        a->gl.VertexArrayAttribFormat(a->vao, i, (int)n[i], 0x1406, 0, off[i]);
        a->gl.VertexArrayAttribBinding(a->vao, i, 0);
        a->gl.EnableVertexArrayAttrib(a->vao, i);
    }
    a->q = calloc(APP_MAXQ * 6, sizeof(app_vtx));
    app_font(a);
    a->gl.CreateFramebuffers(1, &a->read_fbo);
}

static void app_quad(app *a, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, br_v4 c, float mode)
{
    if (a->nq >= APP_MAXQ) return;
    app_vtx *v = a->q + a->nq * 6;
    float px[6] = {x0, x1, x1, x0, x1, x0}, py[6] = {y0, y0, y1, y0, y1, y1};
    float pu[6] = {u0, u1, u1, u0, u1, u0}, pv[6] = {v0, v0, v1, v0, v1, v1};
    for (int i = 0; i < 6; i++) {
        v[i].x = px[i]; v[i].y = py[i]; v[i].u = pu[i]; v[i].v = pv[i];
        v[i].r = c.x; v[i].g = c.y; v[i].b = c.z; v[i].a = c.w; v[i].mode = mode;
    }
    a->nq++;
}

// A filled rectangle; colors are linear (br_rgb).
static void app_rect(app *a, float x, float y, float w, float h, br_v4 c)
{
    app_quad(a, x, y, x + w, y + h, 0, 0, 0, 0, c, 0);
}

static float app_text_width(app *a, float size, char const *s)
{
    float k = size / a->font_px, w = 0;
    for (; *s; s++) if (*s >= 32 && *s < 127) w += a->glyph[*s - 32].adv * k;
    return w;
}

// Text with its baseline at y, size in pixels.
static void app_text(app *a, float x, float y, float size, br_v4 c, char const *s)
{
    if (!a->have_font) return;
    float k = size / a->font_px;
    for (; *s; s++) {
        if (*s < 32 || *s > 126) continue;
        app_glyph *g = &a->glyph[*s - 32];
        float gw = (g->x1 - g->x0) * 1024 * k, gh = (g->y1 - g->y0) * 512 * k;
        float gx = x + g->xoff * k, gy = y + g->yoff * k;
        if (*s != ' ') app_quad(a, gx, gy, gx + gw, gy + gh, g->x0, g->y0, g->x1, g->y1, c, 1);
        x += g->adv * k;
    }
}

// Draws what was queued onto the bound framebuffer (w x h pixels).
static void app_flush(app *a, int w, int h, int encode)
{
    if (!a->nq) return;
    a->gl.NamedBufferData(a->vbo, (ptrdiff_t)a->nq * 6 * (ptrdiff_t)sizeof(app_vtx), a->q, 0x88E0);
    a->gl.Viewport(0, 0, w, h);
    a->gl.Enable(0x0BE2);
    a->gl.BlendFunc(1, 0x0303);
    a->gl.Disable(0x0B71);
    a->gl.UseProgram(a->prog);
    a->gl.ProgramUniform2f(a->prog, a->gl.GetUniformLocation(a->prog, "u_size"), (float)w, (float)h);
    a->gl.ProgramUniform1i(a->prog, a->gl.GetUniformLocation(a->prog, "u_encode"), encode);
    a->gl.BindTextureUnit(0, a->font_tex);
    a->gl.BindVertexArray(a->vao);
    a->gl.DrawArrays(4, 0, a->nq * 6);
    a->gl.Disable(0x0BE2);
    a->nq = 0;
}

// A label at a world point: a dark pill with text, drawn into the picture
// (call from a demo's labels function). Sizes scale with the output.
static void app_label(app *a, br_v3 world, char const *text, br_v4 color)
{
    br_v3 p = br_project(a->e, a->view, world);
    if (p.z <= 0) return;
    float s = (float)a->h / 1080.0f, size = 19 * s;
    float tw = app_text_width(a, size, text), pad = 7 * s;
    float x = p.x - tw / 2, y = p.y;
    app_rect(a, x - pad, y - size - pad * 0.6f, tw + 2 * pad, size + pad * 1.6f, (br_v4){0.01f, 0.012f, 0.016f, 0.72f});
    app_rect(a, x - pad, y - size - pad * 0.6f, 3 * s, size + pad * 1.6f, color);
    app_text(a, x, y, size, (br_v4){0.92f, 0.94f, 0.96f, 1}, text);
}

// Brayer calls this after tone mapping: the demo's labels go into the picture.
static int app_ui_shot;   // --ui: offscreen pictures show the overlay and palette too
static float app_zoom = 1;   // --zoom: the camera's distance times this for the picture (as the wheel)
static void app_hud(app *a);

static void app_overlay_hook(void *ctx, br_engine *e, br_view v, br_passinfo const *pi)
{
    (void)e; (void)v;
    app *a = (app *)ctx;
    if (a->d->labels) a->d->labels(a);
    if (a->headless && app_ui_shot) app_hud(a);
    if (!a->nq) return;
    a->gl.BindFramebuffer(0x8D40, pi->framebuffer);
    app_flush(a, pi->width, pi->height, 0);   // the target is sRGB: linear in
}

// --- assets ------------------------------------------------------------

static int32_t app_decode(void *ctx, br_str bytes, br_arena *ar, br_texdata *out)
{
    (void)ctx;
    int w, h, n;
    unsigned char *px = stbi_load_from_memory((unsigned char const *)bytes.data, (int)bytes.len, &w, &h, &n, 4);
    if (!px) return 0;
    uint8_t *copy = br_alloc(ar, (ptrdiff_t)w * h * 4, 16);
    if (copy) memcpy(copy, px, (size_t)w * h * 4);
    stbi_image_free(px);
    if (!copy) return 0;
    out->rgba = copy;
    out->width = w;
    out->height = h;
    out->srgb = 1;
    return 1;
}

// Loads a glTF (with JPEG and PNG textures). Returns 1 on success.
static int app_load_gltf(app *a, char const *path, br_gltf *g)
{
    char dir[1024];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash) *slash = 0; else snprintf(dir, sizeof dir, ".");
    br_arena s = br_newarena(1 << 24);
    br_str data = br_readfile(&s, path);
    int ok = 0;
    if (data.data) {
        br_gltfio io = br_hostgltf(dir);
        io.decode = app_decode;
        ok = br_gltf_load(a->e, &s, data, &io, g);
    }
    br_freechain(&s);
    if (!ok) fprintf(stderr, "app: could not load %s\n", path);
    return ok;
}

// A Poly Haven model by name (fetched by fetch_assets.py), placed; what was
// loaded is in *g when given.
static br_node app_model_g(app *a, char const *name, br_v3 pos, float yaw, float scale, br_gltf *out)
{
    char path[1024];
    snprintf(path, sizeof path, APP_ASSETS "/models/%s/%s.gltf", name, name);
    br_gltf g;
    br_node none = {0};
    if (!app_load_gltf(a, path, &g)) return none;
    br_node_place(a->e, g.root, pos, br_axis_angle((br_v3){0, 1, 0}, yaw), (br_v3){scale, scale, scale});
    if (out) *out = g;
    return g.root;
}

static br_node app_model(app *a, char const *name, br_v3 pos, float yaw, float scale)
{
    return app_model_g(a, name, pos, yaw, scale, 0);
}

// A Radiance .hdr picture (RGBE, run-length scanlines) as linear floats.
static float *app_read_hdr(char const *path, int *w, int *h)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char line[256];
    int ok = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '\n') { ok = 1; break; }
    }
    if (!ok || !fgets(line, sizeof line, f) || sscanf(line, "-Y %d +X %d", h, w) != 2 || *w <= 0 || *h <= 0 || *w > 32768) {
        fclose(f);
        return 0;
    }
    float *out = malloc((size_t)*w * *h * 3 * sizeof(float));
    unsigned char *row = malloc((size_t)*w * 4);
    for (int y = 0; y < *h && out && row; y++) {
        unsigned char hd[4];
        if (fread(hd, 1, 4, f) != 4) break;
        if (hd[0] == 2 && hd[1] == 2 && (hd[2] << 8 | hd[3]) == *w) {
            for (int c = 0; c < 4; c++)
                for (int x = 0; x < *w;) {
                    int n = fgetc(f);
                    if (n < 0) break;
                    if (n > 128) {
                        int v = fgetc(f);
                        for (n -= 128; n-- > 0 && x < *w;) row[(x++) * 4 + c] = (unsigned char)v;
                    } else {
                        while (n-- > 0 && x < *w) row[(x++) * 4 + c] = (unsigned char)fgetc(f);
                    }
                }
        } else {   // flat
            memcpy(row, hd, 4);
            if (fread(row + 4, 4, (size_t)*w - 1, f) != (size_t)*w - 1) break;
        }
        for (int x = 0; x < *w; x++) {
            unsigned char const *p = row + x * 4;
            float k = p[3] ? ldexpf(1.0f, p[3] - 136) : 0;
            float *o = out + ((size_t)y * *w + x) * 3;
            o[0] = p[0] * k; o[1] = p[1] * k; o[2] = p[2] * k;
        }
    }
    free(row);
    fclose(f);
    return out;
}

// Sets an HDR environment, with its sun taken out into a brayer sun light
// (so the sun casts real shadows, and is not counted twice): pixels much
// brighter than the sky round them are clamped, and the light they held
// becomes the sun's color, intensity and direction. Returns the sun.
static br_light app_hdr_env(app *a, char const *name, float intensity, float rotation, float sun_scale)
{
    char path[1024];
    snprintf(path, sizeof path, APP_ASSETS "/hdri/%s.hdr", name);
    int w, h;
    float *px = app_read_hdr(path, &w, &h);
    br_light none = {0};
    if (!px) {
        fprintf(stderr, "app: no %s (run examples/fetch_assets.py)\n", path);
        br_env_set(a->e, &(br_envdesc){.kind = BR_ENV_SKY});
        return none;
    }
    // the brightest pixel, and a threshold well above the sky
    double sum = 0;
    int best = 0;
    float bl = 0;
    for (int i = 0; i < w * h; i++) {
        float l = 0.2126f * px[i * 3] + 0.7152f * px[i * 3 + 1] + 0.0722f * px[i * 3 + 2];
        sum += l;
        if (l > bl) { bl = l; best = i; }
    }
    float mean = (float)(sum / (w * h)), cap = mean * 24;
    double e[3] = {0, 0, 0};
    for (int y = 0; y < h; y++) {
        double th = APP_PI * (y + 0.5) / h, dw = sin(th) * (APP_PI / h) * (2 * APP_PI / w);
        for (int x = 0; x < w; x++) {
            float *p = px + ((size_t)y * w + x) * 3;
            float l = 0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2];
            if (l <= cap) continue;
            float k = cap / l;
            for (int c = 0; c < 3; c++) { e[c] += p[c] * (1 - k) * dw; p[c] *= k; }
        }
    }
    br_env_set(a->e, &(br_envdesc){.kind = BR_ENV_IMAGE, .pixels = px, .width = w, .height = h, .intensity = intensity,
                                   .rotation = rotation});
    free(px);
    if (e[0] + e[1] + e[2] < 1e-3 || sun_scale <= 0) return none;   // (0: the sun is only taken out)
    // the sun's direction from its pixel (brayer's equirect mapping, rotated)
    float u = ((best % w) + 0.5f) / w, v = ((best / w) + 0.5f) / h;
    float phi = (u - 0.5f) * 2 * (float)APP_PI, th = v * (float)APP_PI;
    br_v3 r = {sinf(th) * sinf(phi), cosf(th), -sinf(th) * cosf(phi)};
    float cr = cosf(rotation), sr = sinf(rotation);
    br_v3 d = {cr * r.x - sr * r.z, r.y, sr * r.x + cr * r.z};   // the inverse of br_env's rotation
    float m = (float)fmax(e[0], fmax(e[1], e[2]));
    return br_light_make(a->e, &(br_lightdesc){.kind = BR_SUN, .direction = {-d.x, -d.y, -d.z},
                                               .color = {(float)(e[0] / m), (float)(e[1] / m), (float)(e[2] / m)},
                                               .intensity = m * intensity * sun_scale, .shadows = 1});
}

// --- the view and commands ---------------------------------------------

static void app_toast(app *a, char const *msg)
{
    snprintf(a->toast, sizeof a->toast, "%.255s", msg);   // long messages cut
    a->toast_until = br_hostclock(0) + 2.5;
    a->need_present = 1;
}

static void app_apply(app *a)
{
    a->vd.width = a->w;
    a->vd.height = a->h;
    br_view_set(a->e, a->view, &a->vd);
}

enum {
    CMD_DEMO = 1000, CMD_FEATURE = 2000, CMD_MSAA = 3000, CMD_SCALE = 3100, CMD_TONE = 3200,
    CMD_BRIGHTER = 3300, CMD_DARKER, CMD_HOME, CMD_STATS, CMD_SHOT, CMD_FULL, CMD_QUIT, CMD_PATH,
};
static struct { char const *name; uint32_t bit; } const app_features[] = {
    {"Shadows", BR_SHADOWS}, {"Ambient occlusion", BR_AO}, {"Bloom", BR_BLOOM}, {"Fog", BR_FOG},
    {"Outlines", BR_OUTLINE}, {"Refinement (still pictures)", BR_REFINE}, {"Sky background", BR_SKY},
    {"Ground grid", BR_GRID}, {"HDR target", BR_HDR}, {"Depth prepass", BR_PREPASS},
};

typedef struct { char label[160]; int id; } app_item;

static int app_items(app *a, app_item *it, int max)
{
    int n = 0;
#define ADD(...) do { if (n < max) { snprintf(it[n].label, sizeof it[n].label, __VA_ARGS__); } } while (0)
    for (int i = 0; i < 16 && a->d->commands[i].name; i++) { ADD("%s", a->d->commands[i].name); it[n++].id = a->d->commands[i].id; }
    for (int i = 0; i < a->nall; i++)
        if (a->all[i] != a->d) { ADD("Demo: %s", a->all[i]->title); it[n++].id = CMD_DEMO + i; }
    for (int i = 0; i < (int)(sizeof app_features / sizeof *app_features); i++) {
        ADD("%s %s", (a->vd.features & app_features[i].bit) ? "Turn off:" : "Turn on:", app_features[i].name);
        it[n++].id = CMD_FEATURE + i;
    }
    int ms[4] = {1, 2, 4, 8};
    for (int i = 0; i < 4; i++) { ADD("Anti-aliasing: %dx MSAA", ms[i]); it[n++].id = CMD_MSAA + ms[i]; }
    int sc[3] = {50, 75, 100};
    for (int i = 0; i < 3; i++) { ADD("Render scale: %d%%", sc[i]); it[n++].id = CMD_SCALE + sc[i]; }
    char const *tn[3] = {"PBR Neutral", "ACES", "Linear"};
    for (int i = 0; i < 3; i++) { ADD("Tone mapping: %s", tn[i]); it[n++].id = CMD_TONE + i; }
    ADD("Exposure: brighter"); it[n++].id = CMD_BRIGHTER;
    ADD("Exposure: darker"); it[n++].id = CMD_DARKER;
    ADD("Camera: back to the start  (Ctrl+R)"); it[n++].id = CMD_HOME;
    ADD("Stats overlay: %s  (Ctrl+H)", a->hud ? "hide" : "show"); it[n++].id = CMD_STATS;
    ADD("Save a screenshot  (Ctrl+S)"); it[n++].id = CMD_SHOT;
    ADD("Full screen  (F11)"); it[n++].id = CMD_FULL;
    ADD("Quit  (Ctrl+Q)"); it[n++].id = CMD_QUIT;
#undef ADD
    return n;
}

static int app_match(char const *label, char const *filter)
{
    // every word of the filter appears in the label, in any order, any case
    char f[256];
    snprintf(f, sizeof f, "%s", filter);
    for (char *w = strtok(f, " "); w; w = strtok(0, " ")) {
        int found = 0;
        for (char const *l = label; *l && !found; l++) {
            int k = 0;
            while (w[k] && l[k] && tolower((unsigned char)w[k]) == tolower((unsigned char)l[k])) k++;
            found = !w[k];
        }
        if (!found) return 0;
    }
    return 1;
}

static void app_switch(app *a, demo const *d);
static void app_screenshot(app *a);
static void app_scripted(app *a);

static void app_command(app *a, int id)
{
    if (id >= CMD_DEMO && id < CMD_DEMO + 100) { app_switch(a, a->all[id - CMD_DEMO]); return; }
    if (id >= CMD_FEATURE && id < CMD_FEATURE + 100) {
        a->vd.features ^= app_features[id - CMD_FEATURE].bit;
        app_apply(a);
        app_toast(a, app_features[id - CMD_FEATURE].name);
        return;
    }
    if (id > CMD_MSAA && id <= CMD_MSAA + 8) { a->vd.msaa = id - CMD_MSAA; app_apply(a); return; }
    if (id > CMD_SCALE && id <= CMD_SCALE + 100) { a->vd.scale = (float)(id - CMD_SCALE) / 100; app_apply(a); return; }
    if (id >= CMD_TONE && id < CMD_TONE + 3) {
        a->vd.tonemap = id - CMD_TONE;
        if (a->vd.tonemap) a->vd.features |= BR_HDR;
        app_apply(a);
        return;
    }
    switch (id) {
    case CMD_BRIGHTER: a->vd.exposure = (a->vd.exposure > 0 ? a->vd.exposure : 1) * 1.25f; app_apply(a); return;
    case CMD_DARKER: a->vd.exposure = (a->vd.exposure > 0 ? a->vd.exposure : 1) / 1.25f; app_apply(a); return;
    case CMD_HOME: br_view_set_camera(a->e, a->view, &a->home, 0.8f); return;
    case CMD_STATS: a->hud = !a->hud; a->need_present = 1; return;
    case CMD_SHOT: app_screenshot(a); return;
    case CMD_FULL: SDL_SetWindowFullscreen(a->win, !(SDL_GetWindowFlags(a->win) & SDL_WINDOW_FULLSCREEN)); return;
    case CMD_QUIT: a->quit = 1; return;
    }
    if (a->d->command) a->d->command(a, id);
}

// --- the overlay the window shows (not part of the picture) -------------

static void app_hud(app *a)
{
    float s = (float)a->h / 1080.0f;
    if (s < 0.75f) s = 0.75f;
    br_stats st = br_view_stats(a->e, a->view);
    if (a->hud) {
        char l[6][128];
        snprintf(l[0], 128, "%s", a->d->title);
        // GPU times arrive two frames late and not for every frame: the
        // last one known is shown; without a window loop timing the frame,
        // the engine's own CPU time is
        if (st.gpu_total_ms > 0) a->last_gpu_ms = (float)st.gpu_total_ms;
        float cpu = a->last_cpu_ms > 0 ? a->last_cpu_ms : (float)(st.cpu_update_ms + st.cpu_draw_ms);
        if (a->last_gpu_ms > 0) snprintf(l[1], 128, "CPU %.2f ms   GPU %.2f ms", cpu, a->last_gpu_ms);
        else snprintf(l[1], 128, "CPU %.2f ms   GPU pending", cpu);
        snprintf(l[2], 128, "%d drawn, %d culled, %.2fM triangles", st.drawn, st.culled, st.triangles / 1e6);
        snprintf(l[3], 128, "frames drawn %lld, skipped %lld", (long long)st.frames_drawn, (long long)st.frames_skipped);
        double wake = br_wake(a->e);
        snprintf(l[4], 128, "%s", st.refine_index ? "refining the still picture" : wake > 1e300 ? "idle: nothing to draw" : "moving");
        snprintf(l[5], 128, "Ctrl+K: commands");
        float x = 18 * s, y = 18 * s, lh = 24 * s;
        app_rect(a, x - 10 * s, y - 8 * s, 380 * s, lh * 6 + 14 * s, (br_v4){0, 0, 0, 0.55f});
        for (int i = 0; i < 6; i++)
            app_text(a, x, y + lh * (i + 0.8f), (i ? 17 : 20) * s, i ? (br_v4){0.8f, 0.83f, 0.86f, 1} : (br_v4){1, 0.75f, 0.3f, 1}, l[i]);
    }
    if (a->toast[0] && br_hostclock(0) < a->toast_until) {
        float tw = app_text_width(a, 20 * s, a->toast);
        app_rect(a, a->w / 2 - tw / 2 - 14 * s, a->h - 70 * s, tw + 28 * s, 40 * s, (br_v4){0, 0, 0, 0.7f});
        app_text(a, a->w / 2 - tw / 2, a->h - 43 * s, 20 * s, (br_v4){1, 1, 1, 1}, a->toast);
    }
    if (a->palette) {
        app_item it[160];
        int n = app_items(a, it, 160), shown[160], ns = 0;
        for (int i = 0; i < n; i++) if (app_match(it[i].label, a->filter)) shown[ns++] = i;
        if (a->sel >= ns) a->sel = ns ? ns - 1 : 0;
        float pw = 640 * s, x = a->w / 2 - pw / 2, y = a->h * 0.16f, lh = 30 * s;
        int rows = ns < 14 ? ns : 14, first = a->sel >= rows ? a->sel - rows + 1 : 0;
        app_rect(a, 0, 0, (float)a->w, (float)a->h, (br_v4){0, 0, 0, 0.25f});
        app_rect(a, x, y, pw, lh * (rows + 1.4f) + 10 * s, (br_v4){0.02f, 0.022f, 0.028f, 1});
        char q[1040];
        snprintf(q, sizeof q, "%s%s", a->typing ? "Path: " : "> ", a->typing ? a->input : a->filter);
        app_text(a, x + 16 * s, y + lh * 0.9f, 21 * s, (br_v4){1, 1, 1, 1}, q);
        app_rect(a, x + 12 * s, y + lh * 1.2f, pw - 24 * s, 1.5f * s, (br_v4){1, 0.6f, 0.15f, 0.8f});
        for (int r = 0; r < rows && !a->typing; r++) {
            int k = first + r;
            float yy = y + lh * (r + 1.4f) + 6 * s;
            if (k == a->sel) app_rect(a, x + 6 * s, yy, pw - 12 * s, lh, (br_v4){0.25f, 0.16f, 0.05f, 0.9f});
            app_text(a, x + 18 * s, yy + lh * 0.7f, 18 * s, (br_v4){0.9f, 0.9f, 0.9f, 1}, it[shown[k]].label);
        }
    }
}

static void app_present(app *a)
{
    // the picture (an sRGB texture) copied as bytes to the window, then the overlay
    a->gl.NamedFramebufferTexture(a->read_fbo, 0x8CE0, br_view_texture(a->e, a->view), 0);
    a->gl.BindFramebuffer(0x8D40, 0);
    a->gl.BlitNamedFramebuffer(a->read_fbo, 0, 0, 0, a->w, a->h, 0, 0, a->w, a->h, 0x4000, 0x2600);
    app_hud(a);
    app_flush(a, a->w, a->h, 1);
    SDL_GL_SwapWindow(a->win);
    a->need_present = 0;
}

static void app_screenshot(app *a)
{
    uint8_t *px = malloc((size_t)a->w * a->h * 4);
    char path[256];
    snprintf(path, sizeof path, "brayer-%s-%ld.png", a->d->name, (long)time(0));
    if (px && br_view_read(a->e, a->view, px) && br_writepng(path, a->w, a->h, px)) {
        char msg[300];
        snprintf(msg, sizeof msg, "Saved %s", path);
        app_toast(a, msg);
    }
    free(px);
}

// --- running a demo ------------------------------------------------------

static void app_diag(void *ctx, br_diag const *d)
{
    (void)ctx;
    fprintf(stderr, "brayer: %.*s\n", (int)d->msg.len, d->msg.data);
}

static br_glfn app_sdl_proc(void *ctx, char const *name)
{
    (void)ctx;
    return (br_glfn)SDL_GL_GetProcAddress(name);
}

static void app_start(app *a, demo const *d)
{
    a->d = d;
    a->arena = br_newarena(1 << 24);
    br_host h = {0};
    h.glproc = a->glproc;
    h.diag = app_diag;
    h.workers = br_hostthreads(0);
    a->e = br_new(&a->arena, &(br_desc){.max_nodes = 150000, .max_meshes = 4096, .max_materials = 2048, .max_textures = 512,
                                       .vertex_bytes = 192 << 20, .index_bytes = 128 << 20}, &h);
    br_clock_set(a->e, br_hostclock, 0);
    memset(&a->vd, 0, sizeof a->vd);
    a->vd.width = a->w;
    a->vd.height = a->h;
    a->view = br_view_make(a->e, &a->vd);
    a->t0 = br_hostclock(0);
    a->now = 0;
    a->state = 0;
    br_update(a->e, 0);
    d->init(a);
    app_apply(a);
    a->home = br_view_get_camera(a->e, a->view);
    br_view_hook(a->e, a->view, BR_HOOK_OVERLAY, app_overlay_hook, a);
    a->need_present = 1;
}

static void app_stop(app *a)
{
    if (a->d && a->d->shutdown) a->d->shutdown(a);
    br_free(a->e);
    br_freechain(&a->arena);
    free(a->state);
    a->state = 0;
}

static void app_switch(app *a, demo const *d)
{
    app_stop(a);
    a->palette = 0;
    app_start(a, d);
    SDL_SetWindowTitle(a->win, d->title);
}

static void app_key(app *a, SDL_KeyboardEvent const *k)
{
    int ctrl = (k->mod & SDL_KMOD_CTRL) != 0;
    if (a->palette) {
        app_item it[160];
        int n = app_items(a, it, 160), shown[160], ns = 0;
        for (int i = 0; i < n; i++) if (app_match(it[i].label, a->filter)) shown[ns++] = i;
        a->need_present = 1;
        if (k->key == SDLK_ESCAPE) { a->palette = a->typing = 0; return; }
        if (a->typing) {
            if (k->key == SDLK_BACKSPACE && a->input[0]) a->input[strlen(a->input) - 1] = 0;
            if (k->key == SDLK_RETURN) { a->palette = a->typing = 0; if (a->on_input) a->on_input(a, a->input); }
            return;
        }
        if (k->key == SDLK_UP && a->sel > 0) a->sel--;
        if (k->key == SDLK_DOWN && a->sel + 1 < ns) a->sel++;
        if (k->key == SDLK_BACKSPACE && a->filter[0]) { a->filter[strlen(a->filter) - 1] = 0; a->sel = 0; }
        if (k->key == SDLK_RETURN && ns) { a->palette = 0; app_command(a, it[shown[a->sel]].id); }
        return;
    }
    if (ctrl && k->key == SDLK_K) { a->palette = 1; a->filter[0] = 0; a->sel = 0; a->need_present = 1; }
    else if (ctrl && k->key == SDLK_Q) a->quit = 1;
    else if (ctrl && k->key == SDLK_S) app_screenshot(a);
    else if (ctrl && k->key == SDLK_H) { a->hud = !a->hud; a->need_present = 1; }
    else if (ctrl && k->key == SDLK_R) app_command(a, CMD_HOME);
    else if (k->key == SDLK_F11) app_command(a, CMD_FULL);
}

// Asks for a line of text in the palette (a path), then calls back.
static void app_ask(app *a, void (*cb)(app *, char const *))
{
    a->palette = 1;
    a->typing = 1;
    a->input[0] = 0;
    a->on_input = cb;
    a->need_present = 1;
}

static int app_window(app *a)
{
    if (!SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 5);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    a->win = SDL_CreateWindow(a->d->title, 1600, 900, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!a->win || !SDL_GL_CreateContext(a->win)) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    SDL_GL_SetSwapInterval(1);
    SDL_StartTextInput(a->win);
    SDL_GetWindowSizeInPixels(a->win, &a->w, &a->h);
    a->glproc = app_sdl_proc;
    app_2d_init(a);
    a->hud = 1;
    app_start(a, a->d);
    app_scripted(a);
    while (!a->quit) {
        // sleep until brayer needs a frame (or input comes)
        double now = br_hostclock(0) - a->t0, wake = br_wake(a->e) - a->now + now;
        int ms = wake > 1e300 ? -1 : (int)((wake - now) * 1000);
        if (a->toast[0] && br_hostclock(0) < a->toast_until) ms = ms < 0 || ms > 100 ? 100 : ms;
        SDL_Event ev;
        int got = ms < 0 ? SDL_WaitEvent(&ev) : (ms > 0 ? SDL_WaitEventTimeout(&ev, ms) : SDL_PollEvent(&ev));
        while (got) {
            switch (ev.type) {
            case SDL_EVENT_QUIT: a->quit = 1; break;
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                SDL_GetWindowSizeInPixels(a->win, &a->w, &a->h);
                app_apply(a);
                break;
            case SDL_EVENT_WINDOW_EXPOSED: a->need_present = 1; break;
            case SDL_EVENT_KEY_DOWN: app_key(a, &ev.key); break;
            case SDL_EVENT_TEXT_INPUT:
                if (a->palette) {
                    char *t = a->typing ? a->input : a->filter;
                    size_t cap = a->typing ? sizeof a->input : sizeof a->filter;
                    if (strlen(t) + strlen(ev.text.text) + 1 < cap) strcat(t, ev.text.text);
                    a->sel = 0;
                    a->need_present = 1;
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                a->drag = ev.button.button;
                a->dragged = 0;
                a->mx = ev.button.x;
                a->my = ev.button.y;
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (a->drag == SDL_BUTTON_LEFT && !a->dragged && a->d->pick && !a->palette) {
                    int ww, wh;   // window points to pixels
                    SDL_GetWindowSize(a->win, &ww, &wh);
                    float k = (float)a->w / (float)(ww > 0 ? ww : 1);
                    br_hit hit;
                    int got_hit = br_pick(a->e, a->view, ev.button.x * k, ev.button.y * k, &hit);
                    a->d->pick(a, &hit, got_hit);
                }
                a->drag = 0;
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (a->drag) {
                    float dx = ev.motion.xrel, dy = ev.motion.yrel;
                    if (fabsf(dx) + fabsf(dy) > 0.5f) a->dragged = 1;
                    br_camera c = br_view_get_camera(a->e, a->view);
                    if (a->drag == SDL_BUTTON_LEFT) c = br_orbit(c, dx * 0.006f, dy * 0.006f, 1);
                    else {
                        br_v3 f = {c.target.x - c.position.x, c.target.y - c.position.y, c.target.z - c.position.z};
                        float dist = sqrtf(f.x * f.x + f.y * f.y + f.z * f.z), k = dist * 0.0015f;
                        br_v3 r = {-f.z, 0, f.x};
                        float rl = sqrtf(r.x * r.x + r.z * r.z);
                        if (rl > 0) { r.x /= rl; r.z /= rl; }
                        br_v3 m = {-r.x * dx * k, dy * k, -r.z * dx * k};
                        c.position.x += m.x; c.position.y += m.y; c.position.z += m.z;
                        c.target.x += m.x; c.target.y += m.y; c.target.z += m.z;
                    }
                    br_view_set_camera(a->e, a->view, &c, 0);
                }
                break;
            case SDL_EVENT_MOUSE_WHEEL: {
                br_camera c = br_view_get_camera(a->e, a->view);
                br_view_set_camera(a->e, a->view, (br_camera[]){br_orbit(c, 0, 0, ev.wheel.y > 0 ? 0.88f : 1.0f / 0.88f)}, 0);
                break;
            }
            }
            got = SDL_PollEvent(&ev);
        }
        a->now = br_hostclock(0) - a->t0;
        double c0 = br_hostclock(0);
        if (a->d->frame) a->d->frame(a, a->now);
        br_update(a->e, a->now);
        int drew = br_draw(a->e, a->view);
        if (drew) a->last_cpu_ms = (float)((br_hostclock(0) - c0) * 1000);
        if (drew || a->need_present) app_present(a);
    }
    app_stop(a);
    SDL_Quit();
    return 0;
}

// --- offscreen: screenshots, videos, benchmarks -------------------------

static char const *app_do[8];   // --do: palette commands run at the start
static int app_ndo;
static float app_pickx = -1, app_picky;   // --pick: a click, as fractions of the picture

static void app_scripted(app *a)
{
    if (app_pickx >= 0 && a->d->pick) {
        br_update(a->e, a->now);
        br_draw(a->e, a->view);   // (picking uses the camera as drawn)
        br_hit hit;
        int got = br_pick(a->e, a->view, app_pickx * a->w, app_picky * a->h, &hit);
        a->d->pick(a, &hit, got);
    }
    for (int k = 0; k < app_ndo; k++) {
        app_item it[160];
        int n = app_items(a, it, 160), i = 0;
        while (i < n && !app_match(it[i].label, app_do[k])) i++;
        if (i < n) app_command(a, it[i].id);
        else fprintf(stderr, "app: no command matches \"%s\"\n", app_do[k]);
    }
}

static int app_offscreen(app *a, char const *shot, char const *video, int bench, double at, double seconds, int fps, int frames)
{
    a->glproc = br_hostgl();
    if (!a->glproc) { fprintf(stderr, "no headless OpenGL 4.5\n"); return 1; }
    a->headless = 1;
    app_2d_init(a);
    app_start(a, a->d);
    app_scripted(a);
    a->hud = app_ui_shot != 0;
    a->palette = app_ui_shot == 2;
    uint8_t *px = malloc((size_t)a->w * a->h * 4);
    int rc = 0;
    if (shot) {
        // step to `at`, then let refinement finish (still pictures converge)
        for (double t = 0; t < at; t += 1.0 / 30) {
            a->now = t;
            if (a->d->frame) a->d->frame(a, t);
            br_update(a->e, t);
            br_draw(a->e, a->view);
        }
        a->now = at;
        if (a->d->frame) a->d->frame(a, at);
        br_update(a->e, at);
        if (app_zoom != 1) {   // (ends a camera path)
            br_draw(a->e, a->view);
            br_camera c = br_view_get_camera(a->e, a->view);
            br_view_set_camera(a->e, a->view, (br_camera[]){br_orbit(c, 0, 0, app_zoom)}, 0);
            br_update(a->e, at);
        }
        for (int i = 0; i < 64 && br_draw(a->e, a->view); i++) br_update(a->e, at);
        rc = !(br_view_read(a->e, a->view, px) && br_writepng(shot, a->w, a->h, px));
        printf("%s: %dx%d at %.1f s\n", shot, a->w, a->h, at);
    } else if (video) {
        char cmd[1024];
        snprintf(cmd, sizeof cmd, "ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgba -s %dx%d -r %d -i - -c:v libx264 "
                                  "-preset slow -crf 17 -pix_fmt yuv420p -movflags +faststart '%s'", a->w, a->h, fps, video);
        FILE *p = popen(cmd, "w");
        if (!p) { fprintf(stderr, "no ffmpeg\n"); return 1; }
        int n = (int)(seconds * fps);
        for (int i = 0; i < n; i++) {
            double t = at + (double)i / fps;
            a->now = t;
            if (a->d->frame) a->d->frame(a, t);
            br_update(a->e, t);
            br_draw(a->e, a->view);
            br_view_read(a->e, a->view, px);
            fwrite(px, 1, (size_t)a->w * a->h * 4, p);
        }
        rc = pclose(p) != 0;
        printf("%s: %dx%d, %d frames\n", video, a->w, a->h, n);
    } else if (bench) {
        void (*finish)(void) = (void (*)(void))a->glproc(0, "glFinish");
        double cpu = 0, gpu = 0, wall = 0, pass[BR_NPASSES] = {0};
        int ng = 0, nw = 0;
        for (int i = 0; i < frames + 30; i++) {
            double t = at + i / 60.0, w0 = br_hostclock(0);
            a->now = t;
            if (a->d->frame) a->d->frame(a, t);
            br_update(a->e, t);
            int drew = br_draw(a->e, a->view);
            double w1 = br_hostclock(0);
            finish();
            double w2 = br_hostclock(0);
            if (i < 30) continue;
            br_stats st = br_view_stats(a->e, a->view);
            cpu += (w1 - w0) * 1000;
            wall += (w2 - w0) * 1000;
            nw++;
            if (drew && st.gpu_total_ms > 0) {
                gpu += st.gpu_total_ms;
                for (int k = 0; k < BR_NPASSES; k++) pass[k] += st.gpu_ms[k];
                ng++;
            }
        }
        br_stats st = br_view_stats(a->e, a->view);
        printf("%-10s %dx%d  cpu %.2f ms  gpu %.2f ms  wall %.2f ms  drawn %d  triangles %.2fM  frames drawn %lld\n", a->d->name,
               a->w, a->h, cpu / nw, ng ? gpu / ng : 0, wall / nw, st.drawn, st.triangles / 1e6, (long long)st.frames_drawn);
        if (ng)
            printf("           gpu passes: shadow %.2f prepass %.2f ao %.2f opaque %.2f blend %.2f post %.2f ms\n",
                   pass[0] / ng, pass[1] / ng, pass[2] / ng, pass[3] / ng, pass[4] / ng, pass[5] / ng);
    }
    free(px);
    app_stop(a);
    return rc;
}

static int app_main(demo const *const *all, int nall, int argc, char **argv)
{
    static app a;
    char const *shot = 0, *video = 0, *name = 0;
    int bench = 0, fps = 30, frames = 300, w = 1920, h = 1080;
    double at = 2, seconds = 10;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--shot") && i + 1 < argc) shot = argv[++i];
        else if (!strcmp(argv[i], "--video") && i + 1 < argc) video = argv[++i];
        else if (!strcmp(argv[i], "--bench")) bench = 1;
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) sscanf(argv[++i], "%dx%d", &w, &h);
        else if (!strcmp(argv[i], "--at") && i + 1 < argc) at = atof(argv[++i]);
        else if (!strcmp(argv[i], "--zoom") && i + 1 < argc) app_zoom = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = atof(argv[++i]);
        else if (!strcmp(argv[i], "--fps") && i + 1 < argc) fps = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--demo") && i + 1 < argc) name = argv[++i];
        else if (!strcmp(argv[i], "--ui")) app_ui_shot = 1;
        else if (!strcmp(argv[i], "--palette") && i + 1 < argc) { app_ui_shot = 2; snprintf(a.filter, sizeof a.filter, "%s", argv[++i]); }
        else if (!strcmp(argv[i], "--do") && i + 1 < argc && app_ndo < 8) app_do[app_ndo++] = argv[++i];
        else if (!strcmp(argv[i], "--pick") && i + 1 < argc) sscanf(argv[++i], "%f,%f", &app_pickx, &app_picky);
        else if (!strcmp(argv[i], "--list")) {
            for (int k = 0; k < nall; k++) printf("%-10s %s: %s\n", all[k]->name, all[k]->title, all[k]->blurb);
            return 0;
        } else {
            fprintf(stderr, "usage: %s [--demo name] [--shot out.png | --video out.mp4 | --bench] [--size WxH] [--at s] "
                            "[--zoom k] [--seconds s] [--fps n] [--frames n] [--do command] [--pick x,y] [--list]\n", argv[0]);
            return 2;
        }
    }
    a.all = nall > 1 ? all : 0;
    a.nall = nall > 1 ? nall : 0;
    a.d = all[0];
    for (int k = 0; name && k < nall; k++) if (!strcmp(all[k]->name, name)) a.d = all[k];
    a.w = w;
    a.h = h;
    if (shot || video || bench) return app_offscreen(&a, shot, video, bench, bench && at == 2 ? 0 : at, seconds, fps, frames);
    return app_window(&a);
}

static br_tex app_jpg(app *a, char const *path, int srgb)
{
    br_arena t = br_newarena(1 << 20);
    br_str data = br_readfile(&t, path);
    br_texdata td;
    br_tex none = {0};
    if (!data.data || !app_decode(0, data, &t, &td)) {
        fprintf(stderr, "app: no %s (run examples/fetch_assets.py)\n", path);
        br_freechain(&t);
        return none;
    }
    td.srgb = srgb;
    br_tex tx = br_tex_make(a->e, &td);
    br_freechain(&t);
    return tx;
}

// A Poly Haven texture set as a material: color, normals, and the packed
// occlusion-roughness-metal map (its channels are brayer's own), laid on
// by world position every `tile` metres.
static br_mat app_texmat(app *a, char const *name, float tile, br_v4 tint)
{
    char p[3][512];
    char const *k[3] = {"diff", "nor_gl", "arm"};
    for (int i = 0; i < 3; i++) snprintf(p[i], 512, APP_ASSETS "/textures/%s/%s_%s_1k.jpg", name, name, k[i]);
    br_matdesc d = {.color = tint, .roughness = 1, .flags = BR_MAT_TRIPLANAR, .tile = tile};
    d.color_tex = app_jpg(a, p[0], 1);
    d.normal_tex = app_jpg(a, p[1], 0);
    d.mr_tex = d.occlusion_tex = app_jpg(a, p[2], 0);
    return br_mat_make(a->e, &d);
}

// A material in one line (linear color from sRGB hex).
static br_mat app_mat(app *a, uint32_t rgb, float metal, float rough)
{
    return br_mat_make(a->e, &(br_matdesc){.color = br_rgb(rgb), .metallic = metal, .roughness = rough});
}

#endif
