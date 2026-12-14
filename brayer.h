// brayer.h: a 3D renderer for plant HMIs, CAD viewers and games, in C99
// License: the Unlicense (public domain); see LICENSE. The inflate in the
// hosted layer is derived from Mark Adler's puff (zlib license, kept there).
//
// Brayer draws scenes of meshes, materials and lights with physically
// based shading, shadows, image lighting and post effects, through OpenGL
// 4.5, on whatever GPU the host has. It is built for modest hardware (an
// integrated Vega 3 is the reference machine) and for pictures that are
// mostly still: when nothing changes, a frame costs nothing, and the host
// is told when the next one is needed.
//
// A brayer is the hand roller a printer uses to spread ink evenly over the
// type before a sheet is pressed: it covers every surface with an even,
// exact coat, which is a renderer's whole job. (Its siblings galley and
// platen are also parts of the press.)
//
// The interface can be included from C++11 (its declarations are
// extern "C"); compile the implementation as C.
//
// This is a single-file library. In exactly one translation unit:
//
//     #define BRAYER_IMPLEMENTATION
//     #include "brayer.h"
//
// The core performs no I/O, has no global state, and allocates only from
// arenas the caller provides, all of it when the engine is made (sizes are
// in br_desc), so a running frame never allocates. BRAYER_HOSTED adds a
// malloc-backed arena, a headless OpenGL context (EGL, no window), PNG
// reading and writing, a clock and workers on pthreads.
//
// The short way (since 1.4) is a whole program in a dozen lines: br_start,
// br_add, br_paint, br_spin, br_sun, br_frame (see "The short way" and
// the hosted layer below). The full interface, used here, leaves the
// window, the loop and the memory to the host.
//
// Example: a lit, shadowed box on a floor, drawn into a texture.
//
//     br_arena   a = br_newarena(1 << 20);                    // HOSTED
//     br_host    h = {0};
//     h.glproc = br_hostgl();             // or the host's own loader
//     br_engine *e = br_new(&a, 0, &h);
//     br_mat  grey = br_mat_make(e, &(br_matdesc){
//                        .color = br_rgb(0x8899aa), .roughness = 0.6f});
//     br_node box = br_node_make(e, &(br_nodedesc){
//                        .mesh = br_box(e, (br_v3){1, 1, 1}), .mat = grey,
//                        .position = {0, 0.5f, 0}});
//     br_node_make(e, &(br_nodedesc){
//         .mesh = br_plane(e, 20, 20), .mat = grey});
//     br_light_make(e, &(br_lightdesc){.kind = BR_SUN,
//         .direction = {-0.4f, -1, -0.3f}, .intensity = 3, .shadows = 1});
//     br_view v = br_view_make(e, &(br_viewdesc){
//         .width = 800, .height = 600, .features = BR_SHADOWS | BR_AO});
//     br_view_set_camera(e, v, &(br_camera){.position = {3, 2, 4}}, 0);
//
//     // The box turns a quarter turn a second, forever. Said once; the
//     // engine animates every frame from then on.
//     br_move(e, box, BR_ROT, &(br_motion){.kind = BR_RATE,
//         .rate = {0, 1.5707963f, 0}});
//
//     for (;;) {
//         double now = host_clock();
//         br_update(e, now);
//         if (br_draw(e, v)) { ... show br_view_texture(e, v) ... }
//         host_sleep_until(br_wake(e));   // forever, if nothing moves
//     }
//
// Errors never crash or abort. A bad argument or a full pool is reported
// to the host's diag callback and the call returns a null handle (id 0)
// or does nothing; every function accepts null handles and ignores them.
//
// License: the Unlicense. This is free and unencumbered software
// released into the public domain; see https://unlicense.org.
//
// ======================================================================
// Design
// ======================================================================
//
// Graphics API. The renderer runs on OpenGL 4.5 core, with functions
// loaded through the host's glproc, so brayer links to nothing and works in
// any context the host made (SDL, GLFW, EGL, a toolkit's GL widget).
// Reasons, measured rather than assumed: Mesa gives a 4.6 core context on
// the reference Vega 3 (radeonsi) and Intel UHD 620 (iris), headless
// through EGL; AMD, NVIDIA and Intel ship 4.5+ on Windows; 4.5 has direct
// state access (fewer binds, fewer driver round trips), glClipControl
// (reversed depth, without which CAD models lose depth precision),
// multi-draw-indirect and compute. Vulkan would cost several thousand
// lines of synchronization and memory management for no gain on these
// GPUs at these draw counts (the CPU cost of a brayer frame is already in
// the tens of microseconds; see STATUS.md). macOS (GL 4.1) is not served;
// the renderer talks to the GPU through a dozen internal functions (the
// "Backend" section of the implementation), which is the seam where a
// Metal or Vulkan backend would go, with shaders from Shokado's Bento or
// translated GLSL. The source hook in br_host already lets a host replace
// any shader.
//
// Data. The scene lives in fixed pools sized by br_desc, as columns of
// arrays indexed by handle (positions, rotations, world matrices, bounds,
// flags each in their own array). A frame is a handful of linear passes
// over dense arrays: evaluate the active motions, update the world
// matrices of what moved, cull, sort, submit. Static objects cost nothing
// per frame but a culling test; nothing is re-uploaded unless it changed.
//
// Motion, not flipbook. Applications state how things move (a speed with
// limits, a target and a duration, an oscillation, a keyframed path) with
// br_move, once, when the motion changes. The engine evaluates every
// motion at every frame's time, and when a new motion replaces one under
// way, the change glides in over the motion's blend time with position
// and speed kept continuous (a critically damped correction), so a value
// coming late from a PLC never makes a part jump. Because motions are
// data, the engine knows when they end, and br_wake tells the host when it
// next needs to draw: never, if nothing moves.
//
// Rendering. Clustered forward shading (Forward+), lights binned per
// cluster on the CPU, with MSAA. Materials are the standard physically
// based model (Filament's equations: GGX distribution, height-correlated
// Smith visibility, Schlick Fresnel, Lambert diffuse, multiple-scattering
// energy compensation). Image lighting from spherical harmonics (diffuse)
// and a prefiltered cubemap (specular). The sun casts stable cascaded
// shadows; spot and point lights share an atlas of shadow tiles; every
// shadow map is re-drawn only where something in it moved (for the sun,
// only the rectangle the moving parts covered). Ambient occlusion,
// bloom, fog, outlines and refinement are passes a view turns on with
// feature bits. All draws of a pipeline go to the GPU in one
// multi-draw-indirect call; per-object data lives in storage buffers;
// culling streams through packed per-drawable records in Morton order,
// taking or leaving whole blocks of 64.
//
// Display colors. Unlit materials, lines, the grid and the background are
// shown exactly as given (within one step of 8 bits): the HDR target's
// alpha carries how much of each sample is lit, and only that part is
// tone mapped.
//
// Composability. A view's features choose its passes. A lean HMI view (no
// feature bits, or BR_SHADOWS | BR_GRID) is one MSAA forward pass straight
// into its output; a rich view adds an HDR target with a tone mapping
// resolve, ambient occlusion, bloom, a depth prepass. Views of one engine share the scene and may differ in
// every feature, so one app can show a plain overview and a detailed
// close-up. Applications add their own GLSL to materials (surface and
// vertex functions, compiled into brayer's shaders and lit by its
// lighting) and their own passes at hook points (br_view_hook), with the
// GL objects of the frame in hand.
//
// Refinement. When a view's picture stops changing, the next frames
// (BR_REFINE, refine_frames of them) are drawn with sub-pixel offsets,
// rotated shadow and occlusion samples, and averaged: the still picture
// converges to a supersampled image, then drawing stops. Motion stays
// sharp (MSAA, no temporal blur); stillness is as clean as an offline
// render.
//
// Threads. br_host.workers, when given, runs motion evaluation, world
// matrix updates and culling in parallel chunks; results are written by
// index, so frames are bit-identical with any number of workers. All GL
// calls are made on the thread that calls br_draw.
#ifndef BRAYER_H
#define BRAYER_H

// The hosted layer needs POSIX; defined here for programs that include
// brayer.h first (otherwise define it before the first system header).
#if defined(BRAYER_IMPLEMENTATION) && (defined(BRAYER_HOSTED) || defined(BRAYER_SDL)) && !defined(_POSIX_C_SOURCE)
#  define _POSIX_C_SOURCE 200809L
#endif

// Version and compatibility. Versions follow semantic versioning. Within
// a major version, everything declared above the IMPLEMENTATION line keeps
// source compatibility: no function, type, field or enum value is removed
// or changes meaning; descriptor structs grow only by fields whose zero
// keeps the old behaviour (so zero-initialized and designated-initializer
// descriptors keep working); new functions and enum values may be added.
// Not covered: binary compatibility (struct sizes; rebuild with the new
// header), anything named br__ (the implementation), the GL state brayer
// leaves bound, and pictures to the pixel (shading may improve within
// the tolerances of the image tests).
#define BRAYER_VERSION_MAJOR 1
#define BRAYER_VERSION_MINOR 7
#define BRAYER_VERSION_PATCH 0
#define BRAYER_VERSION "1.7.0"
#define BRAYER_VERSION_NUMBER (BRAYER_VERSION_MAJOR * 10000 + BRAYER_VERSION_MINOR * 100 + BRAYER_VERSION_PATCH)

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ----------------------------------------------------------------------
// Strings and arenas
// ----------------------------------------------------------------------

// A byte string, not necessarily 0-terminated.
typedef struct { char const *data; ptrdiff_t len; } br_str;
#ifdef __cplusplus
#  define BR_S(s) br_str{(char const *)(s), (ptrdiff_t)sizeof(s)-1}
#else
#  define BR_S(s) (br_str){(char const *)(s), (ptrdiff_t)sizeof(s)-1}
#endif

// Memory comes from an arena: [beg, end) is the free space. A plain arena
// is one fixed block; when it runs out, the operation that needed memory
// fails cleanly. Set grow to let it expand: grow(ctx, &size) returns a new
// block of at least size bytes and stores the block's real size back, or
// returns null. Blocks are chained, never moved, so pointers stay valid.
// drop(ctx, block, size) gives a block back; br_reset and br_freechain
// call it. (The same shape as anvil's, galley's and platen's arenas.)
typedef struct br_arena br_arena;
struct br_arena {
    char  *beg;
    char  *end;
    void *(*grow)(void *ctx, ptrdiff_t *size);
    void  (*drop)(void *ctx, void *block, ptrdiff_t size);
    void  *ctx;
    void  *chain;   // grown blocks, newest first (managed by the library)
};
typedef struct { char *beg, *end; void *chain; } br_mark;
br_mark br_save(br_arena *);
void    br_reset(br_arena *, br_mark);
void    br_freechain(br_arena *);
// Raw allocation, zeroed; null when out of memory.
void   *br_alloc(br_arena *, ptrdiff_t size, ptrdiff_t align);

// ----------------------------------------------------------------------
// Math
// ----------------------------------------------------------------------

// Right-handed, y up, metres; the camera looks down -z. Colors are
// linear RGB (br_rgb converts from the sRGB values of color pickers);
// alpha is coverage, not premultiplied.
typedef struct { float x, y; } br_v2;
typedef struct { float x, y, z; } br_v3;
typedef struct { float x, y, z, w; } br_v4;
typedef br_v4 br_quat;                       // x, y, z, w; (0,0,0,1) is none
typedef struct { float m[16]; } br_m4;       // column-major, as GL

br_v4   br_rgb(uint32_t rgb);                // 0xRRGGBB sRGB to linear, alpha 1
br_v4   br_rgba(uint32_t rgba);              // 0xRRGGBBAA
br_quat br_axis_angle(br_v3 axis, float radians);
br_quat br_qmul(br_quat a, br_quat b);       // a after b
br_quat br_look_rotation(br_v3 forward, br_v3 up);
br_v3   br_qrot(br_quat q, br_v3 v);
br_m4   br_m4_trs(br_v3 t, br_quat r, br_v3 s);
br_m4   br_m4_mul(br_m4 a, br_m4 b);
br_v3   br_m4_point(br_m4 const *m, br_v3 p);

// ----------------------------------------------------------------------
// Handles, host, engine
// ----------------------------------------------------------------------

// Objects are named by handles: a slot index and a generation, so a
// dropped object's handle never names a new one. 0 is no object.
typedef struct { uint32_t id; } br_mesh;
typedef struct { uint32_t id; } br_tex;
typedef struct { uint32_t id; } br_mat;
typedef struct { uint32_t id; } br_shader;
typedef struct { uint32_t id; } br_node;
typedef struct { uint32_t id; } br_light;
typedef struct { uint32_t id; } br_view;
typedef struct { uint32_t id; } br_anim;

// Workers, as anvil's: run(ctx, n, job, arg) calls job(arg, i, w) for
// every i in [0, n), each once, on threads numbered w in [0, nworkers),
// and returns when all have run. Brayer uses run only (lock, unlock, wait
// and wake are for libraries that share one workers struct); its jobs
// write disjoint slots, so the result never depends on the threads.
typedef struct {
    void  (*run)(void *ctx, int32_t n, void (*job)(void *arg, int32_t i, int32_t w), void *arg);
    void  (*lock)(void *ctx);
    void  (*unlock)(void *ctx);
    void  (*wait)(void *ctx);
    void  (*wake)(void *ctx);
    void   *ctx;
    int32_t nworkers;
} br_workers;

enum {
#define BR_DIAGS(X) \
    X(OOM,     "out of memory: the arena is full") \
    X(FULL,    "a pool is full (see br_desc)") \
    X(ARG,     "bad argument") \
    X(HANDLE,  "stale or invalid handle") \
    X(GL,      "OpenGL error or missing function") \
    X(SHADER,  "shader failed to compile or link") \
    X(GLTF,    "glTF input rejected") \
    X(IMAGE,   "image could not be decoded")
#define X(n, s) BR_D_##n,
    BR_DIAGS(X)
#undef X
    BR_D_COUNT
};
typedef struct {
    int32_t code;   // BR_D_
    br_str  msg;    // what and where, e.g. "br_node_make: parent is stale"
} br_diag;

// An OpenGL function as a loader returns it (cast to its real type to
// call), and a loader: a two-line wrapper round the platform's
// (eglGetProcAddress, glfwGetProcAddress, SDL_GL_GetProcAddress), which
// take only the name.
typedef void (*br_glfn)(void);
typedef br_glfn (*br_glproc)(void *ctx, char const *name);

typedef struct br_host br_host;
struct br_host {
    void *ctx;   // passed to every callback
    // OpenGL function lookup (eglGetProcAddress, SDL_GL_GetProcAddress),
    // for a 4.5 core context. With a GPU, every brayer call is made on the
    // thread where that context is current (meshes, textures and the
    // environment are uploaded as they are made). Null: no GPU at all; everything but drawing
    // works (motion, picking, glTF loading), which tests and servers use.
    br_glproc glproc;
    // Every diagnostic, as it happens. Null: dropped.
    void  (*diag)(void *ctx, br_diag const *);
    // Shader source hook: called with each GLSL source brayer generates
    // (stage 0 vertex, 1 fragment, 2 compute) before it is compiled; may
    // return a replacement in the arena (a translated or hand-tuned one),
    // or src unchanged. Null: used as generated.
    br_str (*shader)(void *ctx, int32_t stage, br_str src, br_arena *);
    // Optional workers for the CPU passes of a frame.
    br_workers const *workers;
};

// Sizes of everything, fixed when the engine is made; 0 takes the default
// in brackets. The arena given to br_new must hold br_footprint(desc)
// bytes (about 330 bytes a node), plus, with a GPU, a frame scratch block
// of 400 bytes a node and 4 MiB, plus geometry kept for picking.
typedef struct {
    int32_t max_nodes;       // [16384]
    int32_t max_meshes;      // [1024]
    int32_t max_materials;   // [1024]
    int32_t max_textures;    // [256] layers in each texture size class
    int32_t max_lights;      // [256]
    int32_t max_views;       // [8]
    int32_t max_motions;     // [4096] motions under way at once
    int32_t max_keys;        // [65536] path keyframes, all paths together
    int32_t max_shaders;     // [32] custom material shaders
    int64_t vertex_bytes;    // [64 MiB] GPU geometry: 32 bytes a vertex
    int64_t index_bytes;     // [32 MiB] 4 bytes an index
    int32_t no_pick_geometry;  // 1: keep no CPU copy of meshes; br_pick and
                               // br_raycast then hit nothing (saves memory)
    // (since 1.6) Keep what the GPU holds on the CPU too, so a lost GL
    // context (WebGL drops it when a phone's GPU resets or a tab is put
    // away) is rebuilt by br_gpu_restore. Costs, in the arena: each mesh's
    // GPU form (32 bytes a vertex, 4 an index), each texture's pixels at
    // its size class (4 bytes a texel), an image environment's floats.
    // 1 on, -1 off; 0: on in the web build (BRAYER_WEB), off elsewhere.
    int32_t restorable;
} br_desc;

typedef struct br_engine br_engine;
br_engine *br_new(br_arena *, br_desc const *, br_host const *);
// Releases the GPU objects (the GL context must be current). The arena's
// memory is the caller's to free.
void       br_free(br_engine *);
// A lost GL context (since 1.6; WebGL's webglcontextlost): every GL
// object brayer made is forgotten, no GL call is made, and until
// br_gpu_restore the engine works as one without a GPU (the scene, motion
// and picking go on; br_draw draws nothing and returns 0). br_gpu_restore,
// with the new context current (webglcontextrestored): the GPU objects are
// made again from the copies kept (br_desc.restorable), programs rebuilt
// as they are used, environments baked again. Returns 1 when the engine
// draws again; 0 when it kept no copies (the host then makes its scene
// anew) or the new context cannot draw.
void       br_gpu_lost(br_engine *);
int32_t    br_gpu_restore(br_engine *);
ptrdiff_t  br_footprint(br_desc const *);

// ----------------------------------------------------------------------
// Meshes
// ----------------------------------------------------------------------

// Geometry, copied in. positions are required; normals are computed when
// absent (smooth across shared indices, or flat with BR_MESH_FLAT);
// tangents are computed from uvs when absent and uvs are given. colors are
// 0xAABBGGRR sRGB bytes (glTF's and most files' order), multiplied into
// the material's color. No indices: every three vertices are a triangle.
// With BR_MESH_LINES, indices (or vertices) pair up into line segments,
// drawn width pixels wide (br_matdesc.line_width) and lit as unlit.
enum { BR_MESH_FLAT = 1, BR_MESH_LINES = 2, BR_MESH_NOPICK = 4 };
typedef struct {
    br_v3 const    *positions;
    br_v3 const    *normals;
    br_v4 const    *tangents;   // xyz, w the bitangent's sign
    br_v2 const    *uvs;
    uint32_t const *colors;
    int32_t         nvertices;
    uint32_t const *indices;
    int32_t         nindices;
    int32_t         flags;
} br_meshdata;
br_mesh br_mesh_make(br_engine *, br_meshdata const *);
void    br_mesh_drop(br_engine *, br_mesh);
void    br_mesh_bounds(br_engine *, br_mesh, br_v3 *lo, br_v3 *hi);

// Shapes, centred on the origin (a plane lies in y = 0, facing up; a
// cylinder and a cone stand on y = 0 along +y; a torus lies in y = 0).
// detail: segments around (0 takes a good default).
br_mesh br_box(br_engine *, br_v3 size);
br_mesh br_sphere(br_engine *, float radius, int32_t detail);
br_mesh br_cylinder(br_engine *, float radius, float height, int32_t detail);
br_mesh br_cone(br_engine *, float radius, float height, int32_t detail);
br_mesh br_plane(br_engine *, float width, float depth);
br_mesh br_torus(br_engine *, float radius, float tube, int32_t detail);

// ----------------------------------------------------------------------
// Textures and materials
// ----------------------------------------------------------------------

// A picture for a material: RGBA8 pixels, rows top first. Textures are
// kept in arrays by size class (256, 512, 1024, 2048 square); a picture is
// resampled to the nearest class, so any size works and all materials draw
// in one call. srgb: color data (base color, emissive); 0 for data
// (normals, roughness, occlusion).
typedef struct {
    uint8_t const *rgba;
    int32_t        width, height;
    int32_t        srgb;
} br_texdata;
br_tex br_tex_make(br_engine *, br_texdata const *);
void   br_tex_drop(br_engine *, br_tex);
// New pixels for a texture (since 1.6), of any size: materials using it
// show them from the next frame. For pictures that arrive later than the
// model (decoded off the thread, streamed): make the texture from a
// placeholder, set it when the pixels are there. The texture stays color
// or data as it was made (td->srgb is not read).
void   br_tex_set(br_engine *, br_tex, br_texdata const *);

enum { BR_OPAQUE, BR_MASK, BR_BLEND };              // br_matdesc.alpha
enum {
    BR_MAT_UNLIT        = 1,  // color as given, no lighting (labels, glows)
    BR_MAT_DOUBLE_SIDED = 2,  // both faces drawn and lit
    BR_MAT_NO_SHADOW    = 4,  // casts none
    BR_MAT_TRIPLANAR    = 8,  // textures laid by world position (no uvs)
};
// How a surface looks. Fields are the glTF metallic-roughness model. A 0
// takes the default in brackets, so a zeroed struct (or a compound literal
// naming only what differs) is a white, rough dielectric.
typedef struct {
    br_v4     color;              // base color, linear (br_rgb), alpha ((0,0,0,0): white)
    float     metallic;           // 0 dielectric .. 1 metal
    float     roughness;          // perceptual [0.5]; a mirror: anything under 0.05
    float     reflectance;        // dielectric f0 = 0.16 r^2 [0.5: 4%]
    br_v3     emissive;           // light given off, linear
    float     emissive_strength;  // multiplies emissive [1]
    float     normal_scale;       // [1]
    float     occlusion_strength; // [1]
    float     alpha_cutoff;       // BR_MASK [0.5]
    int32_t   alpha;              // BR_OPAQUE, BR_MASK, BR_BLEND
    int32_t   flags;              // BR_MAT_
    float     tile;               // BR_MAT_TRIPLANAR: metres per repeat [1]
    float     line_width;         // pixels, for BR_MESH_LINES meshes [1.5]
    br_tex    color_tex;          // sRGB: base color and alpha
    br_tex    mr_tex;             // linear: G roughness, B metallic
    br_tex    normal_tex;         // linear, tangent space, +y up (OpenGL)
    br_tex    occlusion_tex;      // linear: R
    br_tex    emissive_tex;       // sRGB
    br_shader shader;             // custom surface/vertex code, or none
    br_v4     params[2];          // for the custom shader: br_params[0..1]
} br_matdesc;
br_matdesc br_mat_defaults(void);  // the defaults, filled in
br_mat     br_mat_make(br_engine *, br_matdesc const *);
void       br_mat_set(br_engine *, br_mat, br_matdesc const *);
// A material's description, with defaults filled in (since 1.1): change
// what differs and give it back to br_mat_set. Zeroed for a stale handle.
br_matdesc br_mat_get(br_engine *, br_mat);
void       br_mat_drop(br_engine *, br_mat);

// Custom material code, GLSL 4.50, compiled into brayer's shaders. surface
// defines `void br_surface(inout br_surf s)`, run for each pixel after the
// material's own inputs are read and before lighting; vertex defines `void
// br_vertex(inout br_vert v)`, run for each vertex after it is placed in
// the world. Either may be empty. What they see:
//
//     struct br_surf {
//         vec3  world;      // position, world space
//         vec3  normal;     // unit, world space, facing the eye
//         vec3  view;       // unit, from the surface toward the eye
//         vec2  uv;
//         vec4  color;      // base color with alpha (material x vertex x tint)
//         float metallic, roughness, occlusion;
//         vec3  emissive;
//         bool  unlit;      // true: color is the result, no lighting
//     };
//     struct br_vert {
//         vec3 world;       // position, world space (move it freely)
//         vec3 normal;      // world space
//         vec2 uv;
//         vec4 color;
//     };
//     float br_time();          // seconds, the engine clock
//     vec4  br_params[2];       // the material's params
//     uint  br_slot;            // the node's slot
//   and in surface code, the light as brayer's lighting sees it:
//     vec3  br_sun_dir();       // unit, toward the sun (0 without one)
//     vec3  br_sun_light();     // the sun's color times intensity
//     float br_sun_shadow(vec3 world, vec3 normal);   // 1 lit .. 0 shadowed
//     vec3  br_ambient(vec3 normal);   // the environment's diffuse light
//
// Brayer's lighting, shadows and fog then apply (with s.unlit, the code's
// color is the result: toon shading lights itself with the functions
// above). A shader may also discard. Code that calls br_time() changes
// with the clock (since 1.4): while a material uses it, br_update counts
// every new time as a change and br_wake says now, so views keep drawing
// (each frame costs a full draw, as with anything moving).
br_shader br_shader_make(br_engine *, br_str surface, br_str vertex);
// Materials using it fall back to brayer's own shading.
void      br_shader_drop(br_engine *, br_shader);

// ----------------------------------------------------------------------
// Nodes
// ----------------------------------------------------------------------

// A node is a place in the scene, with a parent (it moves with it), and
// optionally a mesh drawn with a material. Rotation (0,0,0,0) and scale
// (0,0,0) mean none (identity), so a zeroed desc is a node at the origin.
// tint multiplies the material's base color ((0,0,0,0): white, no tint);
// tint's alpha below 1 draws an opaque material as transparent.
enum {
    BR_HIDDEN    = 1,       // neither it nor its children are drawn
    BR_NO_SHADOW = 2,       // casts none
    BR_NO_PICK   = 4,       // br_pick passes through it
    BR_OUTLINE1  = 1 << 4,  // outlined in the view's outline_colors[0]
    BR_OUTLINE2  = 2 << 4,  // .. [1]
    BR_OUTLINE3  = 3 << 4,  // .. [2]
};
#define BR_OUTLINE_MASK (3 << 4)
typedef struct {
    br_node  parent;
    br_mesh  mesh;
    br_mat   mat;
    br_v3    position;
    br_quat  rotation;
    br_v3    scale;
    br_v4    tint;
    uint32_t flags;      // BR_HIDDEN ...
    uint32_t layers;     // seen by views whose layers share a bit (0: 1)
    uint32_t user;       // the application's, returned by br_pick
} br_nodedesc;
br_node br_node_make(br_engine *, br_nodedesc const *);
// Drops the node and all its descendants.
void    br_node_drop(br_engine *, br_node);
// Places a node now, ending any motion of position, rotation and scale.
void    br_node_place(br_engine *, br_node, br_v3 position, br_quat rotation, br_v3 scale);
void    br_node_set(br_engine *, br_node, br_nodedesc const *);   // all but parent
void    br_node_set_flags(br_engine *, br_node, uint32_t flags);
void    br_node_set_tint(br_engine *, br_node, br_v4 tint);
br_m4   br_node_world(br_engine *, br_node);
// The world bounds of a node and its descendants' meshes.
int32_t br_node_bounds(br_engine *, br_node, br_v3 *lo, br_v3 *hi);
// Walking the tree (since 1.1): a node's first child, and the next of its
// parent's children; {0} when there is none. The child of {0} is the
// first top-level node.
br_node br_node_child(br_engine *, br_node);
br_node br_node_next(br_engine *, br_node);

// ----------------------------------------------------------------------
// Motion
// ----------------------------------------------------------------------

// A channel of a node: position (xyz), rotation (a quaternion; motions
// of rotation give axis * angle in xyz), scale (xyz), tint (rgba).
enum { BR_POS, BR_ROT, BR_SCALE, BR_TINT, BR_NCHANNELS };
enum {
    BR_HOLD,    // stays at `to`
    BR_TWEEN,   // from where it is shown now to `to`, over duration, eased
    BR_RATE,    // from `from` at start, changing by `rate` a second, held
                // inside [lo, hi] where limited is set (rotation: the
                // angle about rate's axis, limits in lo.x and hi.x)
    BR_WAVE,    // from + amp * sin(2 pi (t - start) / period); rotation:
                // swinging about amp's axis, amp's length the angle
    BR_PATH,    // keyframes (glTF animation), see br_motion.keys
};
enum { BR_EASE_LINEAR, BR_EASE_INOUT, BR_EASE_IN, BR_EASE_OUT, BR_EASE_BACK };
// How a channel moves from now on. Every time is on the engine clock (the
// `now` given to br_update); start may be in the past (a motion already
// under way, from a PLC's timestamp) or the future.
typedef struct {
    int32_t       kind;       // BR_HOLD ...
    double        start;      // when it began or begins
    br_v4         to;         // HOLD, TWEEN (rotation: a quaternion)
    float         duration;   // TWEEN: seconds
    int32_t       ease;       // TWEEN: BR_EASE_
    br_v4         from;       // RATE, WAVE: the value at start (rotation:
                              // a quaternion; (0,0,0,0): as shown now)
    br_v4         rate;       // RATE: units a second (rotation: axis * rad/s)
    int32_t       limited;    // RATE: lo and hi apply
    br_v4         lo, hi;     // RATE: limits
    float         soft;       // RATE: slows smoothly over this distance into a limit
    br_v4         amp;        // WAVE
    float         period;     // WAVE: seconds
    // PATH: nkeys keyframes, times[i] seconds after start, values[i] four
    // floats each (cubic: in-tangent, value, out-tangent, 12 floats each).
    float const  *times;
    float const  *values;
    int32_t       nkeys;
    int32_t       interp;     // 0 linear (rotation: slerp), 1 step, 2 cubic
    int32_t       loop;       // PATH: repeats
    float         speed;      // PATH: playback rate (0: 1)
    // When this motion replaces one under way, the difference between the
    // two dies away over about blend seconds, position and speed kept
    // continuous (critically damped): no jump, no kick. 0: it jumps.
    float         blend;
} br_motion;
void br_move(br_engine *, br_node, int32_t channel, br_motion const *);
// Ends a channel's motion, keeping the value shown now.
void br_stop(br_engine *, br_node, int32_t channel);
// The value a channel shows now, and whether it is moving.
br_v4   br_shown(br_engine *, br_node, int32_t channel);
int32_t br_moving(br_engine *, br_node, int32_t channel);

// Keyframed animation over many nodes (from glTF): played, each of its
// channels becomes a BR_PATH motion on its node.
void br_anim_play(br_engine *, br_anim, double start, float speed, int32_t loop);
void br_anim_stop(br_engine *, br_anim);
float br_anim_length(br_engine *, br_anim);
// Stops it and gives back its keyframes.
void  br_anim_drop(br_engine *, br_anim);

// ----------------------------------------------------------------------
// Lights and environment
// ----------------------------------------------------------------------

enum { BR_SUN, BR_POINT, BR_SPOT };
// Intensities are linear, in the scene's own units; with the default
// exposure (1), a sun of intensity 3 and an environment of 1 give a
// daylight picture with colors near their br_rgb values. Point and spot
// lights fall off with the inverse square of distance, smoothly to zero at
// range (0: where they fall below 1/256 of the sun's default).
typedef struct {
    int32_t kind;
    br_node parent;       // it moves with this node (0: fixed in the world)
    br_v3   position;     // point, spot
    br_v3   direction;    // sun, spot: the way the light travels
    br_v3   color;        // linear; (0,0,0): white
    float   intensity;
    float   range;
    float   inner, outer; // spot: cone half-angles, radians
    int32_t shadows;      // sun: cascaded shadows (one sun may); spot: a
                          // tile of the shadow atlas; point: six tiles (the
                          // atlas has 16)
} br_lightdesc;
br_light br_light_make(br_engine *, br_lightdesc const *);
void     br_light_set(br_engine *, br_light, br_lightdesc const *);
// A light's description (since 1.1); zeroed for a stale handle.
br_lightdesc br_light_get(br_engine *, br_light);
void     br_light_drop(br_engine *, br_light);

// The light from all around: a procedural sky (zenith to horizon to
// ground colors, with the sun's glow), a uniform color, or an
// equirectangular HDR picture (linear RGB floats). It lights every lit
// surface (diffuse and reflections) and, with BR_SKY, is the background.
// A picture stays on the GPU at its own resolution, with mips (8 bytes a
// texel plus a third), and the background is drawn from it: for a sharp
// sky, give it about as many texels a radian as the screen has pixels a
// radian (width / 2pi against height / (2 tan(fov / 2))); 4096 wide is
// 652, a 1080p screen at a 60 degree field is 935.
enum { BR_ENV_SKY, BR_ENV_COLOR, BR_ENV_IMAGE };
typedef struct {
    int32_t      kind;
    br_v3        zenith, horizon, ground;  // SKY (0: a clear day); COLOR: zenith
    float        intensity;                // 0: 1
    float const *pixels;                   // IMAGE: width*height*3 floats
    int32_t      width, height;
    float        rotation;                 // about y, radians
} br_envdesc;
void br_env_set(br_engine *, br_envdesc const *);

// ----------------------------------------------------------------------
// Views
// ----------------------------------------------------------------------

// What a view draws from. fov is the vertical field of view in radians
// (0: 60 degrees); ortho > 0 makes it orthographic, ortho metres tall.
// far 0: infinite (depth is reversed floating point either way, so near
// can be small: 0 takes 0.05). up (0,0,0): +y.
typedef struct {
    br_v3 position, target, up;
    float fov, ortho, near, far;
} br_camera;

// Features: each turns on passes; the cost column is measured on the
// Vega 3 at 1280x720 (STATUS.md has the numbers).
enum {
    BR_SHADOWS = 1 << 0,   // the sun's cascaded shadows
    BR_AO      = 1 << 1,   // screen-space ambient occlusion (adds a depth pass)
    BR_BLOOM   = 1 << 2,   // bright light spills (HDR target)
    BR_FOG     = 1 << 3,   // height fog, lit by the sun
    BR_OUTLINE = 1 << 4,   // outlines round BR_OUTLINEn nodes
    BR_REFINE  = 1 << 5,   // still pictures converge to supersampled ones
    BR_SKY     = 1 << 6,   // the environment is the background
    BR_GRID    = 1 << 7,   // an endless ground grid at y = 0
    BR_PREPASS = 1 << 8,   // depth first, then each pixel shaded once (worth
                           // it with many lights or costly materials; costs
                           // a pass over the geometry)
    BR_HDR     = 1 << 9,   // HDR target and separate tone mapping pass
                           // (implied by BLOOM, AO, OUTLINE, REFINE)
    // The rich look (since 1.4): sun shadows, ambient occlusion, the sky
    // behind, a subtle bloom, still pictures refined. br_start's view.
    BR_RICH    = BR_SHADOWS | BR_AO | BR_SKY | BR_BLOOM | BR_REFINE,
};
enum { BR_TONE_NEUTRAL, BR_TONE_ACES, BR_TONE_LINEAR };
typedef struct {
    int32_t  width, height;   // pixels
    int32_t  msaa;            // samples: 1, 2, 4, 8 (0: 4)
    uint32_t features;        // BR_SHADOWS ...
    int32_t  tonemap;         // BR_TONE_ (NEUTRAL keeps chosen colors true)
    float    exposure;        // linear multiplier (0: 1)
    br_v4    background;      // linear, when not BR_SKY ((0,0,0,0): dark grey)
    uint32_t layers;          // nodes seen (0: all)
    float    scale;           // render scale (0: 1), e.g. 0.75 on a slow GPU
    float    min_pixels;      // nodes smaller than this on screen are not
                              // drawn (small-feature culling, for CAD; 0: off)
    // shadows
    int32_t  shadow_size;     // texels a cascade side (0: 2048)
    int32_t  cascades;        // 1..4 (0: 3)
    float    shadow_distance; // metres covered (0: fits the scene)
    // effects
    float    ao_radius;       // metres (0: 0.6)
    float    ao_strength;     // 0..1 (0: 0.8)
    float    bloom;           // strength (0: 0.04)
    float    fog_density;     // per metre at fog_height (0: 0.01)
    float    fog_height;      // metres (0: 0)
    float    fog_falloff;     // per metre upward (0: 0.2)
    br_v3    fog_color;       // (0,0,0): the environment's horizon
    br_v4    outline_colors[3];
    float    outline_width;   // pixels (0: 2)
    int32_t  refine_frames;   // (0: 16)
    float    grid_step;       // metres between lines (0: 1)
    br_v4    grid_color;      // (0,0,0,0): faint grey
    // Draw into the host's framebuffer (a GL name; 0 is the default one)
    // instead of the view's own texture.
    int32_t  to_framebuffer;
    uint32_t framebuffer;
    // Color grading (since 1.1), after tone mapping, on lit pixels only
    // (display colors stay exact); any of these implies BR_HDR. Zero
    // leaves the picture unchanged.
    br_v3    grade_gain;       // white balance: a multiplier per channel ((0,0,0): none)
    float    grade_saturation; // added to 1: -1 grey, 0.2 richer
    float    grade_contrast;   // added to 1, about the middle of the display range
    float    vignette;         // darkening toward the corners, 0 to 1
} br_viewdesc;
br_view  br_view_make(br_engine *, br_viewdesc const *);
void     br_view_set(br_engine *, br_view, br_viewdesc const *);
void     br_view_drop(br_engine *, br_view);
// The camera follows a path (since 1.1): through keys[0..n), key i reached
// times[i] seconds after start (times increasing), positions and targets on
// Catmull-Rom curves, fov and ortho linearly; looping if asked. The engine
// moves the camera every frame (br_wake knows); br_view_set_camera ends
// the path. The keys are copied.
void     br_view_camera_path(br_engine *, br_view, br_camera const *keys, float const *times, int32_t n,
                             double start, int32_t loop);
// Sets the camera; over glide seconds (eased), or at once with 0.
void     br_view_set_camera(br_engine *, br_view, br_camera const *, float glide);
br_camera br_view_get_camera(br_engine *, br_view);   // as shown now
// The view's output: an RGBA8 sRGB texture (GL name), width x height.
uint32_t br_view_texture(br_engine *, br_view);
// Copies the last drawn picture to rgba (width*height*4 bytes, rows top
// first). Waits for the GPU: for tests and screenshots, not every frame.
int32_t  br_view_read(br_engine *, br_view, uint8_t *rgba);
// Reading the picture back without waiting (since 1.2), for hosts that show
// it through the CPU. br_view_read_begin, after a br_draw that drew, starts
// copying that picture into a buffer the CPU can read, and returns at once
// (1: started; 0: nothing drawn yet). br_view_read_end never waits: it
// copies the newest picture whose copy has finished to rgba (width*height*4
// bytes, rows top first, as br_view_read) and returns 1, or returns 0 when
// none has finished since the last 1. So pictures arrive about a frame
// late, in order, each at most once:
//
//     if (br_draw(e, v)) br_view_read_begin(e, v);
//     if (br_view_read_end(e, v, rgba)) show(rgba);
//
// Two copies can be in flight. While both are and neither has finished,
// br_draw on that view waits its turn (returns 0, keeps the change, and
// br_wake still says now): drawing never outruns the GPU by more than two
// pictures, so they arrive at the GPU's pace, not behind a queue of frames
// nobody will see. A begin while both are in flight runs when one has been
// read out, copying the newest picture by then; the last picture always
// arrives. No call touches a buffer the GPU is writing. A copy begun
// before the view's size changed is dropped (rgba is sized for the view as
// it is described now), and so are copies the view's targets were rebuilt
// under. Costs two buffers of width*height*4 bytes once used. Call
// both on the thread that draws.
int32_t  br_view_read_begin(br_engine *, br_view);
int32_t  br_view_read_end(br_engine *, br_view, uint8_t *rgba);

// Orbit-camera arithmetic for input handlers: turn by dx, dy radians about
// the target, then move closer by zoom (1: same distance, 0.9: nearer).
br_camera br_orbit(br_camera, float dx, float dy, float zoom);
// Moves the camera to show the given box whole.
br_camera br_frame_box(br_camera, br_v3 lo, br_v3 hi, float aspect);

// ----------------------------------------------------------------------
// Frames
// ----------------------------------------------------------------------

// Evaluates every motion at now (seconds, any monotonic clock the app
// keeps; the same clock motions' start times use), updates world
// matrices. Once per frame, before br_draw. Costs nothing measurable when
// nothing moves.
void    br_update(br_engine *, double now);
// Draws a view if what it shows changed (or it is refining). Returns 1 if
// it drew, 0 if the last picture still stands (no GPU work done).
int32_t br_draw(br_engine *, br_view);
// When a frame is next needed: now or earlier while anything moves, a
// later time when a motion begins or ends then, +infinity when nothing
// will change until the app calls in.
double  br_wake(br_engine *);

// What the last frame of a view cost. GPU times come from timer queries
// read back two frames later (never waited for).
enum {
    BR_PASS_SHADOW, BR_PASS_PREPASS, BR_PASS_AO, BR_PASS_OPAQUE,
    BR_PASS_BLEND, BR_PASS_POST, BR_NPASSES
};
typedef struct {
    double  cpu_update_ms;   // br_update
    double  cpu_draw_ms;     // br_draw, CPU side, of which:
    double  cpu_cull_ms;     //   culling and sorting what the camera sees
    double  cpu_shadow_ms;   //   choosing what each cascade redraws
    double  cpu_submit_ms;   //   uploads and GL calls
    double  gpu_ms[BR_NPASSES];
    double  gpu_total_ms;
    int32_t drawn;           // nodes drawn in the main pass
    int32_t culled;          // nodes not drawn: out of view
    int32_t commands;        // indirect draw commands submitted
    int32_t calls;           // GL draw calls made
    int64_t triangles;
    int32_t shadow_maps_drawn;   // sun cascades and light atlas tiles redrawn
    int32_t refine_index;    // which refinement frame (0: not refining)
    int64_t gpu_bytes;       // GPU memory the engine and view hold
    int64_t frames_drawn, frames_skipped;
} br_stats;
br_stats br_view_stats(br_engine *, br_view);
void     br_clock_set(br_engine *, double (*clock)(void *ctx), void *ctx);   // for cpu_*_ms

// ----------------------------------------------------------------------
// Hooks
// ----------------------------------------------------------------------

// A custom pass: called during br_draw with the frame's GL objects bound,
// to draw with GL directly. Brayer's GL state is restored after.
enum {
    BR_HOOK_OPAQUE,   // after opaque things, before transparent (HDR, MSAA)
    BR_HOOK_BLEND,    // after transparent things (HDR, MSAA)
    BR_HOOK_OVERLAY,  // after tone mapping, onto the output (sRGB)
    BR_NHOOKS
};
typedef struct {
    int32_t  hook;
    uint32_t framebuffer;      // bound for drawing
    int32_t  width, height, samples;
    uint32_t depth_texture;    // the pass's depth (reversed: 1 near, 0 far)
    br_m4    view, proj;       // proj with reversed depth
    br_camera camera;
    double   time;
    int32_t  refine_index;     // >0 while refining: jittered projection
} br_passinfo;
typedef void (*br_hookfn)(void *ctx, br_engine *, br_view, br_passinfo const *);
void br_view_hook(br_engine *, br_view, int32_t hook, br_hookfn, void *ctx);
// A hook's drawing changes the picture from frame to frame: call this so
// the view is drawn again (otherwise brayer sees nothing changed).
void br_touch(br_engine *);
// Begins building every shader program the view's next picture needs
// (since 1.6), all at once, so the driver compiles them together (on
// threads of its own where it can: KHR_parallel_shader_compile in
// browsers) instead of one after another inside the first br_draw.
// Returns 1 when all are built, 0 while some still compile: it never
// waits; call it each frame. Programs needed later (a new kind of
// material, a feature turned on) are built on first use, as before.
// While it says 0, br_draw draws a preview (since 1.7): simple shading
// (base color and its texture, the sun unshadowed, the ambient light; no
// material code, no effects) once the preview's own program is built (a
// third of the full one's time; the rest are begun a frame after it, as a
// browser compiles one at a time), and 0 before; the full picture follows
// when br_view_warm says 1. A page that wants no preview draws only then.
int32_t br_view_warm(br_engine *, br_view);

// ----------------------------------------------------------------------
// Picking and projection
// ----------------------------------------------------------------------

typedef struct {
    br_node  node;
    uint32_t user;      // the node's user value
    float    distance;  // along the ray
    br_v3    position;  // world
    br_v3    normal;    // world, unit, facing the ray
    int32_t  triangle;  // index in the mesh
} br_hit;
// The nearest node under pixel (x, y) of a view (from the top left),
// tested against triangles (on the CPU, from a BVH built on first use; no
// GPU readback). Returns 1 on a hit.
int32_t br_pick(br_engine *, br_view, float x, float y, br_hit *);
int32_t br_raycast(br_engine *, br_v3 origin, br_v3 dir, uint32_t layers, br_hit *);
// Where a world point is in a view: x, y pixels from the top left, z the
// distance in front of the camera (negative: behind). For placing 2D
// labels over the 3D picture.
br_v3   br_project(br_engine *, br_view, br_v3 world);

// ----------------------------------------------------------------------
// glTF 2.0
// ----------------------------------------------------------------------

// Loads a .gltf (JSON) or .glb into the engine: its meshes, materials,
// textures, node tree and animations, under one new root node. External
// files (buffers, images by URI) come from fetch; images are decoded by
// decode (the hosted layer's br_hostgltf decodes PNG). Every count, index
// and offset is checked; hostile input is rejected with BR_D_GLTF, never
// read out of bounds. Not supported: skins, morph targets, sparse
// accessors, cameras, KHR extensions other than
// KHR_materials_emissive_strength and KHR_materials_unlit.
typedef struct {
    void   *ctx;
    int32_t (*fetch)(void *ctx, br_str uri, br_arena *, br_str *out);
    int32_t (*decode)(void *ctx, br_str bytes, br_arena *, br_texdata *out);
    // (since 1.6; may be null) Called with the texture made from each
    // picture decode just gave, before the next decode: a host that
    // decodes later (a browser decodes images off its main thread) gives
    // decode a placeholder, notes which texture it became here, and fills
    // it in with br_tex_set when the pixels arrive.
    void    (*made)(void *ctx, br_tex);
} br_gltfio;
// What a load made; the arrays live in the engine (scratch may be freed).
typedef struct {
    br_node  root;        // every node loaded is under it
    br_anim *anims;
    br_mesh *meshes;      // one per glTF primitive
    br_mat  *materials;
    br_tex  *textures;
    int32_t  nanims, nmeshes, nmaterials, ntextures, nnodes;
    br_v3    lo, hi;      // bounds of everything loaded
} br_gltf;
// scratch holds the parse (freed by the caller after). Returns 1 on
// success; on failure, what was made before the problem stays loaded (and
// br_gltf_drop removes it).
int32_t br_gltf_load(br_engine *, br_arena *scratch, br_str data,
                     br_gltfio const *, br_gltf *out);
// Removes everything a load made: nodes, meshes, materials, textures,
// animations. The struct is zeroed.
void    br_gltf_drop(br_engine *, br_gltf *);

// ----------------------------------------------------------------------
// The short way (since 1.4)
// ----------------------------------------------------------------------

// The common cases, one call each. Each is a few lines of the calls above
// and returns the same handles, so everything above still applies to what
// they make (br_mat_set, br_node_set, br_move, br_light_set, ...):
//
//     br_node box = br_add(e, br_box(e, (br_v3){1, 1, 1}),
//                          br_paint(e, 0xe8853a, 0.4f, 0), (br_v3){0, 0.5f, 0});
//     br_spin(e, box, (br_v3){0, 1.57f, 0});    // a quarter turn a second
//     br_sun(e, (br_v3){-0.4f, -1, -0.3f});
//     br_look(e, (br_v3){3, 2, 4}, (br_v3){0, 0.5f, 0});
//
// A material from a 0xRRGGBB color (sRGB, as color pickers give it), a
// roughness (0.05 polished .. 1 matte; 0 takes 0.5) and metallic (0 paint,
// plastic, wood; 1 metal).
br_mat   br_paint(br_engine *, uint32_t rgb, float roughness, float metallic);
// A top-level node drawing mesh with mat, at position.
br_node  br_add(br_engine *, br_mesh, br_mat, br_v3 position);
// Turns forever from where it is now: rate is an axis times its speed in
// radians a second ({0, 1.57f, 0}: a quarter turn a second about +y).
void     br_spin(br_engine *, br_node, br_v3 rate);
// Moves to and fro about where it is now, amp metres each way, once every
// period seconds (0: 1), forever.
void     br_bob(br_engine *, br_node, br_v3 amp, float period);
// Moves to position over seconds, easing in and out, from where it is
// shown now (0 seconds: at once). A new glide while one is under way
// takes over smoothly.
void     br_glide(br_engine *, br_node, br_v3 position, float seconds);
// A sun shining along direction: warm white (1, 0.96, 0.9), intensity 3
// (daylight with the default sky), casting shadows.
br_light br_sun(br_engine *, br_v3 direction);
// The engine's main view: the view in the first slot (the first made,
// unless it was dropped); {0} if there is none.
br_view  br_main_view(br_engine *);
// Points the main view's camera from eye at target.
void     br_look(br_engine *, br_v3 eye, br_v3 target);

// ----------------------------------------------------------------------
// Hosted layer
// ----------------------------------------------------------------------

// BRAYER_SDL (since 1.4) adds a window to the hosted layer, and implies it.
#if defined(BRAYER_SDL) && !defined(BRAYER_HOSTED)
#  define BRAYER_HOSTED
#endif
#ifdef BRAYER_HOSTED
// The hosted layer uses POSIX (clock_gettime, pthreads, dlopen): compile
// the translation unit with _POSIX_C_SOURCE >= 200809L (or gnu99).
//
// A growable arena backed by malloc, blocks of at least blocksize.
br_arena br_newarena(ptrdiff_t blocksize);
// A headless OpenGL 4.5 core context (EGL surfaceless; no window, no
// display server), made current on this thread. Returns the glproc for
// br_host, or null. The context lives until the process ends.
br_glproc br_hostgl(void);
// The GPU's name (GL_RENDERER), once br_hostgl succeeded.
char const *br_hostgl_renderer(void);
// Makes br_hostgl's context current on this thread again (since 1.3), for
// a host that also keeps a GL context of its own on the thread (a
// toolkit's window): call it before brayer's calls once the other has been
// current. Returns 1 when brayer's context is current after (for e, when
// given: its objects are there). Calls made while another context is
// current are reported (BR_D_GL) and do nothing. A toolkit that made its
// own context current before and still believes it is (SDL's accelerated
// window surface) then draws into brayer's: give it its context back after
// brayer's calls (SDL: SDL_GL_MakeCurrent(window, NULL)).
int32_t br_hostgl_current(br_engine *);
// Workers on pthreads: n threads (0: one per processor).
br_workers const *br_hostthreads(int32_t n);
// Monotonic seconds.
double  br_hostclock(void *ctx);
void    br_hostsleep(double seconds);
br_str  br_readfile(br_arena *, char const *path);
int32_t br_writefile(char const *path, br_str);
// PNG: encode RGBA8 (stored, zlib, CRC; no compression to speak of) and
// decode any non-interlaced 8-bit PNG to RGBA8.
int32_t br_writepng(char const *path, int32_t w, int32_t h, uint8_t const *rgba);
int32_t br_png_decode(br_arena *, br_str png, br_texdata *out);
// glTF I/O for files: fetch relative to dir, decode PNG.
br_gltfio br_hostgltf(char const *dir);
//
// A whole program (since 1.4): br_start makes the GL context, the engine
// and its main view; br_frame shows it in a window, br_snap writes it to
// a PNG; br_end frees it all.
//
//     #define BRAYER_IMPLEMENTATION
//     #define BRAYER_SDL                 // windows through SDL3
//     #include "brayer.h"
//
//     int main(void)
//     {
//         br_engine *e = br_start("hello", 960, 600);
//         if (!e) return 1;
//         br_spin(e, br_add(e, br_box(e, (br_v3){1, 1, 1}),
//                           br_paint(e, 0xe8853a, 0.4f, 0),
//                           (br_v3){0, 0.5f, 0}), (br_v3){0, 1, 0});
//         br_sun(e, (br_v3){-0.4f, -1, -0.3f});
//         while (br_frame(e)) {}
//         br_end(e);
//     }
//
// The view is w x h pixels with BR_RICH features (br_view_set changes
// them), looking from (0, 2, 6) at (0, 0.5, 0); the environment is the
// default sky. With a title, br_start opens a resizable window with an
// OpenGL 4.5 context through SDL3: define BRAYER_SDL where the
// implementation is compiled and link SDL3 (pkg-config sdl3); without
// BRAYER_SDL a title is an error. With title 0 there is no window: it
// draws offscreen in br_hostgl's context (no display needed). The clock
// starts at 0. Diagnostics go to stderr. One at a time: br_start before
// br_end of the last one returns null, as does any failure (said on
// stderr).
br_engine *br_start(char const *title, int32_t w, int32_t h);
// One frame in br_start's window: waits for input or until br_wake (so
// it sleeps while nothing moves), updates, and draws if the picture
// changed. Dragging with the left button turns the camera about its
// target, the wheel moves it nearer or further. Returns 0 once the
// window is closed or Esc pressed (and at once without a window), so:
// while (br_frame(e)) { ... your per-frame work ... }. A program that
// must run on a schedule of its own (polling a PLC every 100 ms) states
// changes as motion, or runs its own loop (docs/customizing.md).
int32_t br_frame(br_engine *);
// Draws the main view as it is at time seconds on br_start's clock, until
// the picture is final (refined), and writes it to a PNG at path. Without
// a window only. Returns 1 on success.
int32_t br_snap(br_engine *, char const *path, double time);
// Frees the engine, its memory, and the window and context if any.
void    br_end(br_engine *);
#endif

#ifdef BRAYER_WEB
// WebGL 2 in a browser (since 1.5): the implementation compiled to wasm32
// with BRAYER_WEB, which selects the GLES3 profile (GLSL ES 3.00 shaders,
// data textures for storage buffers, a draw call a command). Its GL
// functions are wasm imports (module "env") named br_gl_<Name>, given by
// web/brayer-webgl.js over a WebGL 2 context; docs/backend.md lists them.
// The glproc for br_host:
//     br_engine *e = br_new(&arena, 0, &(br_host){.glproc = br_webgl()});
// A view with to_framebuffer draws into the canvas. Workers, files and
// image decoding are the page's: textures and glTF bytes come from it.
br_glproc br_webgl(void);
#endif

#ifdef __cplusplus
}
#endif
#endif  // BRAYER_H

// ======================================================================
//                            IMPLEMENTATION
// ======================================================================
#ifdef BRAYER_IMPLEMENTATION
#ifndef BRAYER_IMPLEMENTED
#define BRAYER_IMPLEMENTED

// The GPU profile: OpenGL 4.5 core, or OpenGL ES 3.0 / WebGL 2
// (BRAYER_GLES3; BRAYER_WEB implies it). The ES profile's differences are
// tested as constants (BR__ES), so both paths are always compiled.
#if defined(BRAYER_WEB) && !defined(BRAYER_GLES3)
#  define BRAYER_GLES3
#endif
#ifdef BRAYER_GLES3
#  define BR__ES 1
#else
#  define BR__ES 0
#endif
#ifdef BRAYER_WEB
#  define BR__WEB 1
#else
#  define BR__WEB 0
#endif

// Requirements: the C library's <math.h> (sqrtf, sinf, cosf, acosf,
// atan2f, expf, powf, logf, floorf, ceilf) and <string.h> (memcpy,
// memset). Nothing else; the core does no I/O.
#include <math.h>
#include <string.h>

#define br__i8  int8_t
#define br__u8  uint8_t
#define br__i16 int16_t
#define br__u16 uint16_t
#define br__i32 int32_t
#define br__u32 uint32_t
#define br__i64 int64_t
#define br__u64 uint64_t
typedef int32_t   b32;
typedef ptrdiff_t iz;

#define BR__COUNT(a) ((iz)(sizeof(a) / sizeof(*(a))))
#define BR__MIN(a, b) ((a) < (b) ? (a) : (b))
#define BR__MAX(a, b) ((a) > (b) ? (a) : (b))
#define BR__CLAMP(x, a, b) ((x) < (a) ? (a) : (x) > (b) ? (b) : (x))
#define BR__PI 3.14159265358979f
#define BR__INF (1.0 / 0.0)

#ifdef BRAYER_DEBUG
#  define BR__ASSERT(c) do { if (!(c)) __builtin_trap(); } while (0)
#else
#  define BR__ASSERT(c) ((void)0)
#endif

// ----------------------------------------------------------------------
// Memory
// ----------------------------------------------------------------------

typedef struct br__chunk { struct br__chunk *prev; iz size; } br__chunk;

void *br_alloc(br_arena *a, iz size, iz align)
{
    if (!a || size < 0 || align <= 0 || (align & (align - 1))) return 0;
    for (;;) {
        if (a->beg) {
            iz pad = (iz)(-(uintptr_t)a->beg & (uintptr_t)(align - 1));
            if (size <= a->end - a->beg - pad) {
                char *r = a->beg + pad;
                a->beg = r + size;
                memset(r, 0, (size_t)size);
                return r;
            }
        }
        if (!a->grow) return 0;
        iz hdr = (iz)sizeof(br__chunk);
        if (size > PTRDIFF_MAX / 2 - hdr - align) return 0;
        iz want = size + hdr + align, got = want;
        void *blk = a->grow(a->ctx, &got);
        if (!blk) return 0;
        if (got < want) {
            if (a->drop) a->drop(a->ctx, blk, got);
            return 0;
        }
        br__chunk *c = (br__chunk *)blk;
        c->prev = (br__chunk *)a->chain;
        c->size = got;
        a->chain = c;
        a->beg = (char *)(c + 1);
        a->end = (char *)blk + got;
    }
}

br_mark br_save(br_arena *a)
{
    br_mark m;
    m.beg = a->beg;
    m.end = a->end;
    m.chain = a->chain;
    return m;
}

void br_reset(br_arena *a, br_mark m)
{
    while (a->chain && a->chain != m.chain) {
        br__chunk *c = (br__chunk *)a->chain;
        a->chain = c->prev;
        if (a->drop) a->drop(a->ctx, c, c->size);
    }
    a->beg = m.beg;
    a->end = m.end;
}

void br_freechain(br_arena *a)
{
    br_mark m = {0, 0, 0};
    br_reset(a, m);
}

#define BR__NEW(a, T, n) ((T *)br_alloc((a), (iz)sizeof(T) * (iz)(n), (iz)_Alignof_(T)))
#if defined(__GNUC__) || defined(__clang__)
#  define _Alignof_(T) __alignof__(T)
#else
#  define _Alignof_(T) 16
#endif

// Memory a drop gives back: blocks taken from the engine's arena are kept
// on a free list (first fit, split) and reused before the arena is asked
// again, so engines that make and drop meshes, shaders, animations and
// glTF models for as long as they run do not grow without bound.
typedef struct { char *p; iz n; } br__fblock;
typedef struct { br__fblock *b; int32_t n, cap; } br__heap;

// Best fit, the rest of the block kept; blocks are sorted by address and
// neighbours merge when freed, so churn of mixed sizes settles.
static void *br__heap_alloc(br_arena *a, br__heap *h, iz size)
{
    size = (size + 15) & ~(iz)15;
    int32_t best = -1;
    for (int32_t i = 0; h && i < h->n; i++)
        if (h->b[i].n >= size && (best < 0 || h->b[i].n < h->b[best].n)) best = i;
    if (best >= 0) {
        char *p = h->b[best].p;
        h->b[best].p += size;
        h->b[best].n -= size;
        if (h->b[best].n == 0) {
            memmove(h->b + best, h->b + best + 1, (size_t)(h->n - best - 1) * sizeof *h->b);
            h->n--;
        }
        memset(p, 0, (size_t)size);
        return p;
    }
    return br_alloc(a, size, 16);
}

static void br__heap_free(br__heap *h, void *pv, iz size)
{
    char *p = (char *)pv;
    size = (size + 15) & ~(iz)15;
    if (!h || !p || size <= 0) return;
    int32_t i = 0;
    while (i < h->n && h->b[i].p < p) i++;
    b32 left = i > 0 && h->b[i - 1].p + h->b[i - 1].n == p;
    b32 right = i < h->n && p + size == h->b[i].p;
    if (left && right) {
        h->b[i - 1].n += size + h->b[i].n;
        memmove(h->b + i, h->b + i + 1, (size_t)(h->n - i - 1) * sizeof *h->b);
        h->n--;
    } else if (left) {
        h->b[i - 1].n += size;
    } else if (right) {
        h->b[i].p = p;
        h->b[i].n += size;
    } else if (h->n < h->cap) {
        memmove(h->b + i + 1, h->b + i, (size_t)(h->n - i) * sizeof *h->b);
        h->b[i].p = p;
        h->b[i].n = size;
        h->n++;
    }   // the list is full: the block is lost (bounded, never corrupting)
}

static b32 br__streq(br_str a, char const *b)
{
    iz n = (iz)strlen(b);
    return a.len == n && (n == 0 || !memcmp(a.data, b, (size_t)n));
}

// ----------------------------------------------------------------------
// Math
// ----------------------------------------------------------------------

static br_v3 br__v3(float x, float y, float z) { br_v3 r; r.x = x; r.y = y; r.z = z; return r; }
static br_v4 br__v4(float x, float y, float z, float w) { br_v4 r; r.x = x; r.y = y; r.z = z; r.w = w; return r; }
static br_v3 br__add(br_v3 a, br_v3 b) { return br__v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static br_v3 br__sub(br_v3 a, br_v3 b) { return br__v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static br_v3 br__mul(br_v3 a, float s) { return br__v3(a.x * s, a.y * s, a.z * s); }
static float br__dot(br_v3 a, br_v3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static br_v3 br__cross(br_v3 a, br_v3 b)
{
    return br__v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static float br__len(br_v3 a) { return sqrtf(br__dot(a, a)); }
static br_v3 br__norm(br_v3 a)
{
    float l = br__len(a);
    return l > 1e-30f ? br__mul(a, 1 / l) : br__v3(0, 0, 0);
}
static br_v3 br__vmin(br_v3 a, br_v3 b) { return br__v3(BR__MIN(a.x, b.x), BR__MIN(a.y, b.y), BR__MIN(a.z, b.z)); }
static br_v3 br__vmax(br_v3 a, br_v3 b) { return br__v3(BR__MAX(a.x, b.x), BR__MAX(a.y, b.y), BR__MAX(a.z, b.z)); }
static br_v4 br__v4add(br_v4 a, br_v4 b) { return br__v4(a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w); }
static br_v4 br__v4sub(br_v4 a, br_v4 b) { return br__v4(a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w); }
static br_v4 br__v4mul(br_v4 a, float s) { return br__v4(a.x * s, a.y * s, a.z * s, a.w * s); }
static float br__v4dot(br_v4 a, br_v4 b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
static br_v4 br__v4lerp(br_v4 a, br_v4 b, float t) { return br__v4add(a, br__v4mul(br__v4sub(b, a), t)); }

static float br__srgb_to_linear(float c)
{
    return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

br_v4 br_rgb(uint32_t rgb)
{
    return br__v4(br__srgb_to_linear((float)((rgb >> 16) & 255) / 255),
                  br__srgb_to_linear((float)((rgb >> 8) & 255) / 255),
                  br__srgb_to_linear((float)(rgb & 255) / 255), 1);
}

br_v4 br_rgba(uint32_t rgba)
{
    br_v4 c = br_rgb(rgba >> 8);
    c.w = (float)(rgba & 255) / 255;
    return c;
}

static br_quat br__qid(void) { return br__v4(0, 0, 0, 1); }

static br_quat br__qnorm(br_quat q)
{
    float l = sqrtf(br__v4dot(q, q));
    return l > 1e-30f ? br__v4mul(q, 1 / l) : br__qid();
}

br_quat br_axis_angle(br_v3 axis, float a)
{
    br_v3 n = br__norm(axis);
    float s = sinf(a * 0.5f);
    if (n.x == 0 && n.y == 0 && n.z == 0) return br__qid();
    return br__v4(n.x * s, n.y * s, n.z * s, cosf(a * 0.5f));
}

br_quat br_qmul(br_quat a, br_quat b)
{
    return br__v4(a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
                  a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                  a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
                  a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z);
}

static br_quat br__qconj(br_quat q) { return br__v4(-q.x, -q.y, -q.z, q.w); }

// A rotation as a vector (axis times angle, the shorter way) and back.
static br_v3 br__qlog(br_quat q)
{
    if (q.w < 0) q = br__v4mul(q, -1);
    float s = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z);
    if (s < 1e-9f) return br__v3(2 * q.x, 2 * q.y, 2 * q.z);
    float a = 2 * atan2f(s, q.w);
    return br__v3(q.x / s * a, q.y / s * a, q.z / s * a);
}

static br_quat br__qexp(br_v3 r)
{
    float a = br__len(r);
    return a < 1e-12f ? br__qid() : br_axis_angle(r, a);
}

br_v3 br_qrot(br_quat q, br_v3 v)
{
    br_v3 u = br__v3(q.x, q.y, q.z);
    br_v3 t = br__mul(br__cross(u, v), 2);
    return br__add(br__add(v, br__mul(t, q.w)), br__cross(u, t));
}

static br_quat br__slerp(br_quat a, br_quat b, float t)
{
    float d = br__v4dot(a, b);
    if (d < 0) { b = br__v4mul(b, -1); d = -d; }
    if (d > 0.9995f) return br__qnorm(br__v4lerp(a, b, t));
    float th = acosf(BR__CLAMP(d, -1.0f, 1.0f)), s = sinf(th);
    return br__v4add(br__v4mul(a, sinf((1 - t) * th) / s), br__v4mul(b, sinf(t * th) / s));
}

br_quat br_look_rotation(br_v3 fwd, br_v3 up)
{
    br_v3 f = br__norm(fwd), z = br__mul(f, -1);
    br_v3 x = br__norm(br__cross(up, z));
    if (br__dot(x, x) < 0.5f) x = br__norm(br__cross(br__v3(1, 0, 0), z));
    br_v3 y = br__cross(z, x);
    float m00 = x.x, m11 = y.y, m22 = z.z, tr = m00 + m11 + m22;
    br_quat q;
    if (tr > 0) {
        float s = sqrtf(tr + 1) * 2;
        q = br__v4((y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, s / 4);
    } else if (m00 > m11 && m00 > m22) {
        float s = sqrtf(1 + m00 - m11 - m22) * 2;
        q = br__v4(s / 4, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s);
    } else if (m11 > m22) {
        float s = sqrtf(1 + m11 - m00 - m22) * 2;
        q = br__v4((y.x + x.y) / s, s / 4, (z.y + y.z) / s, (z.x - x.z) / s);
    } else {
        float s = sqrtf(1 + m22 - m00 - m11) * 2;
        q = br__v4((z.x + x.z) / s, (z.y + y.z) / s, s / 4, (x.y - y.x) / s);
    }
    return br__qnorm(q);
}

br_m4 br_m4_trs(br_v3 t, br_quat q, br_v3 s)
{
    br_m4 m;
    float x = q.x, y = q.y, z = q.z, w = q.w;
    float xx = x * x, yy = y * y, zz = z * z, xy = x * y, xz = x * z, yz = y * z;
    float wx = w * x, wy = w * y, wz = w * z;
    m.m[0] = (1 - 2 * (yy + zz)) * s.x; m.m[1] = 2 * (xy + wz) * s.x;       m.m[2] = 2 * (xz - wy) * s.x;       m.m[3] = 0;
    m.m[4] = 2 * (xy - wz) * s.y;       m.m[5] = (1 - 2 * (xx + zz)) * s.y; m.m[6] = 2 * (yz + wx) * s.y;       m.m[7] = 0;
    m.m[8] = 2 * (xz + wy) * s.z;       m.m[9] = 2 * (yz - wx) * s.z;       m.m[10] = (1 - 2 * (xx + yy)) * s.z; m.m[11] = 0;
    m.m[12] = t.x; m.m[13] = t.y; m.m[14] = t.z; m.m[15] = 1;
    return m;
}

br_m4 br_m4_mul(br_m4 a, br_m4 b)
{
    br_m4 r;
    for (int c = 0; c < 4; c++)
        for (int k = 0; k < 4; k++)
            r.m[c * 4 + k] = a.m[k] * b.m[c * 4] + a.m[4 + k] * b.m[c * 4 + 1] +
                             a.m[8 + k] * b.m[c * 4 + 2] + a.m[12 + k] * b.m[c * 4 + 3];
    return r;
}

br_v3 br_m4_point(br_m4 const *m, br_v3 p)
{
    return br__v3(m->m[0] * p.x + m->m[4] * p.y + m->m[8] * p.z + m->m[12],
                  m->m[1] * p.x + m->m[5] * p.y + m->m[9] * p.z + m->m[13],
                  m->m[2] * p.x + m->m[6] * p.y + m->m[10] * p.z + m->m[14]);
}

static br_v3 br__m4dir(br_m4 const *m, br_v3 p)
{
    return br__v3(m->m[0] * p.x + m->m[4] * p.y + m->m[8] * p.z,
                  m->m[1] * p.x + m->m[5] * p.y + m->m[9] * p.z,
                  m->m[2] * p.x + m->m[6] * p.y + m->m[10] * p.z);
}

static br_m4 br__m4id(void)
{
    br_m4 m;
    memset(&m, 0, sizeof m);
    m.m[0] = m.m[5] = m.m[10] = m.m[15] = 1;
    return m;
}

// General inverse (cofactors); identity when singular.
static br_m4 br__m4inv(br_m4 const *a)
{
    float const *m = a->m;
    float inv[16];
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
    float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    br_m4 r;
    if (det == 0) return br__m4id();
    for (int i = 0; i < 16; i++) r.m[i] = inv[i] / det;
    return r;
}

static br_m4 br__lookat(br_v3 eye, br_v3 at, br_v3 up)
{
    br_v3 f = br__norm(br__sub(at, eye));
    br_v3 s = br__norm(br__cross(f, up));
    if (br__dot(s, s) < 0.5f) s = br__norm(br__cross(f, fabsf(f.y) < 0.9f ? br__v3(0, 1, 0) : br__v3(1, 0, 0)));
    br_v3 u = br__cross(s, f);
    br_m4 m = br__m4id();
    m.m[0] = s.x; m.m[4] = s.y; m.m[8] = s.z;
    m.m[1] = u.x; m.m[5] = u.y; m.m[9] = u.z;
    m.m[2] = -f.x; m.m[6] = -f.y; m.m[10] = -f.z;
    m.m[12] = -br__dot(s, eye);
    m.m[13] = -br__dot(u, eye);
    m.m[14] = br__dot(f, eye);
    return m;
}

// Reversed depth for clip depth in [0, 1] (glClipControl): near maps to
// 1, far (or infinity) to 0, so float depth keeps its precision far off.
static br_m4 br__persp(float fovy, float aspect, float n, float f)
{
    br_m4 m;
    memset(&m, 0, sizeof m);
    float t = 1 / tanf(fovy * 0.5f);
    m.m[0] = t / aspect;
    m.m[5] = t;
    m.m[11] = -1;
    if (f <= 0) {
        m.m[10] = 0;
        m.m[14] = n;
    } else {
        m.m[10] = n / (f - n);
        m.m[14] = f * n / (f - n);
    }
    return m;
}

static br_m4 br__ortho_rev(float hw, float hh, float n, float f)
{
    br_m4 m;
    memset(&m, 0, sizeof m);
    m.m[0] = 1 / hw;
    m.m[5] = 1 / hh;
    m.m[10] = 1 / (f - n);
    m.m[14] = f / (f - n);
    m.m[15] = 1;
    return m;
}

// Plain orthographic for clip depth [0, 1], near 0 (shadow maps).
static br_m4 br__ortho01(float l, float r, float b, float t, float n, float f)
{
    br_m4 m;
    memset(&m, 0, sizeof m);
    m.m[0] = 2 / (r - l);
    m.m[5] = 2 / (t - b);
    m.m[10] = -1 / (f - n);
    m.m[12] = -(r + l) / (r - l);
    m.m[13] = -(t + b) / (t - b);
    m.m[14] = -n / (f - n);
    m.m[15] = 1;
    return m;
}

// Six planes (ax + by + cz + d >= 0 inside) from a view-projection with
// clip depth [0, 1]; reversed depth only swaps which plane is near.
static void br__planes(br_m4 const *vp, br_v4 *pl)
{
    float const *m = vp->m;
    for (int i = 0; i < 6; i++) {
        int row = i / 2;
        float s = (i & 1) ? -1.0f : 1.0f;
        if (i < 4) {
            pl[i] = br__v4(m[3] + s * m[row], m[7] + s * m[4 + row], m[11] + s * m[8 + row], m[15] + s * m[12 + row]);
        } else if (i == 4) {
            pl[i] = br__v4(m[2], m[6], m[10], m[14]);                         // z >= 0
        } else {
            pl[i] = br__v4(m[3] - m[2], m[7] - m[6], m[11] - m[10], m[15] - m[14]);   // z <= w
        }
        float l = sqrtf(pl[i].x * pl[i].x + pl[i].y * pl[i].y + pl[i].z * pl[i].z);
        if (l > 0) pl[i] = br__v4mul(pl[i], 1 / l);
    }
}

// ----------------------------------------------------------------------
// Engine state
// ----------------------------------------------------------------------

// A pool of slots: generation per slot (odd while alive), free list.
typedef struct {
    uint32_t *gen;
    int32_t  *free;
    int32_t   nfree, hi, cap;
} br__pool;

static b32 br__pool_init(br_arena *a, br__pool *p, int32_t cap)
{
    p->gen = BR__NEW(a, uint32_t, cap);
    p->free = BR__NEW(a, int32_t, cap);
    p->cap = cap;
    return p->gen && p->free;
}

// A new slot, or -1 when full. Slot 0 is never used (id 0 is "none").
static int32_t br__pool_take(br__pool *p)
{
    int32_t i;
    if (p->nfree) i = p->free[--p->nfree];
    else if (p->hi + 1 < p->cap) i = ++p->hi;
    else return -1;
    p->gen[i] = (p->gen[i] + 1) | 1;
    return i;
}

static void br__pool_give(br__pool *p, int32_t i)
{
    p->gen[i] = (p->gen[i] + 1) & ~1u;
    p->free[p->nfree++] = i;
}

// Handles: slot in the low 20 bits, generation's low 12 bits above.
static uint32_t br__handle(br__pool *p, int32_t i) { return (uint32_t)i | (p->gen[i] & 0xfff) << 20; }

static int32_t br__slot(br__pool *p, uint32_t id)
{
    int32_t i = (int32_t)(id & 0xfffff);
    if (!id || i <= 0 || i > p->hi || !(p->gen[i] & 1) || (p->gen[i] & 0xfff) != id >> 20) return -1;
    return i;
}

// The GPU's view of the scene (std430, mirrored in the shaders).
typedef struct {
    float    row[3][4];   // world matrix, rows
    uint32_t mat, flags, tint, pad;
} br__ginst;
typedef struct {
    float    color[4];
    float    emissive[4];       // rgb * strength, alpha cutoff
    float    pbr[4];            // metallic, roughness, f0, normal scale
    float    misc[4];           // occlusion strength, tile, line width, -
    uint32_t tex[4];            // color, mr, normal, occlusion
    uint32_t tex2[4];           // emissive, flags, -, -
    float    params[2][4];
} br__gmat;
typedef struct {
    float pos[4];               // xyz, 1/range^2
    float color[4];             // rgb * intensity, kind
    float dir[4];               // spot direction (toward travel), -
    float spot[4];              // scale, offset
    float shadow[4];            // first atlas tile, -, -, on
} br__glight;
typedef struct { uint32_t count, instances, first, base, baseinst; } br__cmd;
typedef struct { float pos[3]; uint32_t nrm, tan; float uv[2]; uint32_t col; } br__vtx;

// A mesh's picking BVH (built on first use).
typedef struct { br_v3 lo, hi; int32_t left, first, count; } br__bnode;   // leaf: count > 0
typedef struct br__bvh { br__bnode *n; int32_t nn; uint32_t *tri; } br__bvh;

typedef struct {
    int32_t   vfirst, vcount, ifirst, icount;
    br_v3     lo, hi;
    int32_t   lines;
    br_v3    *cpu_pos;      // kept for picking (unless no_pick_geometry)
    br__vtx  *keep_v;       // restorable: the vertices and indices as uploaded
    uint32_t *keep_i;
    uint32_t *cpu_idx;
    int32_t   cpu_vcap, cpu_icap;   // how many each was allocated for (freed by these)
    struct br__bvh *bvh;    // built on first pick
} br__mesh;

typedef struct {
    br_matdesc d;
    int32_t    pipe;        // pipeline class: alpha, sides, shader
} br__mat;

typedef struct {
    int32_t cls;            // size class 0..3
    int32_t layer;
    int32_t srgb;
    uint8_t *keep;          // the pixels at the class's size (restorable)
} br__tex;

typedef struct {
    br_str  surface, vertex;
    b32     timed;          // its code calls br_time(): it changes with the clock
} br__shaderent;

typedef struct {
    br_lightdesc d;
} br__light;

// A motion under way (one per node and channel).
typedef struct {
    int32_t   node, ch;
    br_motion m;            // times/values point into the engine's key pool
    br_v4     from;         // TWEEN, RATE/WAVE rotation: the starting value
    br_v4     off, offv;    // blend: value and speed difference at bt0
    double    bt0;          // blend start
    float     bw;           // blend rate (1/s), 0 none
    int32_t   keys;         // first key in the pool, -1 none
    int32_t   owned;        // floats of the pool this motion owns
} br__motion;

// Keyframe animation: channels of nodes.
typedef struct {
    int32_t node, ch, interp, nkeys, keys;   // keys: index in the pool
} br__achan;
typedef struct {
    br__achan *ch;
    int32_t    nch, cap;
    float      length;
} br__anim;

// Range allocator for the geometry buffers (first fit, coalescing).
typedef struct { int32_t at, n; } br__range;
typedef struct {
    br__range *free;
    int32_t    nfree, cap;
} br__ranges;

typedef struct br__view br__view;
typedef struct br__gl br__gl;

// A drawable node as culling sees it, packed and in drawable order, so
// every culling loop streams through memory instead of gathering from
// the node columns.
enum { BR__DH_HIDDEN = 1, BR__DH_CASTER = 2, BR__DH_OUTLINE = 4, BR__DH_LINES = 8 };
typedef struct br__dhot {
    br_v3    lo, hi;
    uint32_t slot, mver, layers;
    uint16_t mesh, pipe;
    uint8_t  bits, pad[3];
} br__dhot;

struct br_engine {
    br_arena  *arena;
    br_host    host;
    br_desc    d;
    br__gl    *gl;            // null: no GPU
    double     now;
    b32        started;
    uint64_t   version;       // bumped by every change a picture shows
    double   (*clock)(void *ctx);
    void      *clockctx;
    double     update_ms;

    // nodes, as columns
    br__pool   nodes;
    int32_t   *parent, *child, *sibling;     // -1 none
    br_v3     *pos, *scl;
    br_quat   *rot;
    br_v4     *tint;
    float    (*world)[12];                   // 3 rows of 4
    br_v3     *wlo, *whi;                    // world bounds of the node's mesh
    int32_t   *mesh, *mat;                   // slots, 0 none
    uint32_t  *flags, *layers, *user;
    int32_t  (*motion)[BR_NCHANNELS];        // motion slot or -1
    uint8_t   *dirty;                        // local transform changed
    uint8_t   *wdirty;                       // world changed this update
    uint32_t  *mver;                         // world update count when it last moved
    uint32_t   nupdates;
    uint32_t   mat_version;
    int32_t   *order;                        // parents before children
    int32_t    norder;
    b32        topo_dirty, any_dirty;
    int32_t    ginst_lo, ginst_hi;           // GPU instance range to upload
    br__ginst *ginst;                        // CPU copy of the instance buffer
    uint32_t  *drawable;                     // nodes with meshes, in Morton order of their centres
    int32_t    ndrawable;
    b32        drawable_dirty;
    uint32_t   dver;                         // bumped when the drawable list is rebuilt
    int32_t   *dpos;                         // a node's place in drawable
    br_v3     *blo, *bhi;                    // bounds of each block of 64 drawables
    uint8_t   *bdirty;
    uint16_t  *pipe;                         // each node's pipeline (see br__pipe_of)
    uint8_t   *caster;                       // casts a shadow
    uint32_t  *mkey;                         // scratch for the Morton sort
    struct br__dhot *dhot;                   // what culling reads, in drawable order
    uint8_t   *hidden;                       // effective (with ancestors)
    int32_t   *bfs;                          // scratch for the order

    // motions
    br__motion *mo;
    int32_t    *mofree, nmofree, mohi;
    int32_t    *active, nactive;             // motion slots under way
    float      *keys;                        // pool of floats for paths
    double      wake;                        // earliest wake, from update

    // resources
    br__pool   meshes, mats, texs, shaders, lights, views, anims;
    br__mesh  *meshv;
    br__mat   *matv;
    br__tex   *texv;
    br__shaderent *shaderv;
    br__light *lightv;
    br__view **viewv;
    br__anim  *animv;
    br__ranges vranges, iranges, kranges;
    br__heap   heap;                         // given-back blocks (see br__heap_alloc)
    // restorable (br_desc.restorable): what the GPU holds, kept; the GL
    // state while the context is lost
    b32        restorable, lost;
    float     *keep_env;                     // an image environment's pixels
    iz         keep_env_n;
    br__gl    *gl_lost;
    int32_t    layers_used[4];               // texture layers per class
    int32_t   *layer_free[4];
    int32_t    nlayer_free[4];
    b32        mats_dirty;
    br_envdesc env;
    b32        env_dirty;
    float      sh[9][3];                     // environment irradiance, SH9
    br_v3      sky_zen, sky_hor, sky_gnd;
    b32        timed;                        // a material's code calls br_time()
    double     timed_now;                    // the time the picture was last bumped for it
    uint64_t   timed_version;                // the version timed was found at
};

static void br__diag(br_engine *e, int32_t code, char const *msg)
{
    if (e && e->host.diag) {
        br_diag d;
        d.code = code;
        d.msg.data = msg;
        d.msg.len = (iz)strlen(msg);
        e->host.diag(e->host.ctx, &d);
    }
}

static int32_t br__node(br_engine *e, br_node n)
{
    if (!e || !n.id) return -1;
    int32_t i = br__slot(&e->nodes, n.id);
    if (i < 0) br__diag(e, BR_D_HANDLE, "stale node handle");
    return i;
}

static int32_t br__res(br_engine *e, br__pool *p, uint32_t id, char const *what)
{
    if (!e || !id) return -1;
    int32_t i = br__slot(p, id);
    if (i < 0) br__diag(e, BR_D_HANDLE, what);
    return i;
}

static void br__ranges_init(br_arena *a, br__ranges *r, int32_t total, int32_t cap)
{
    r->free = BR__NEW(a, br__range, cap);
    r->cap = cap;
    if (r->free) {
        r->free[0].at = 0;
        r->free[0].n = total;
        r->nfree = 1;
    }
}

static int32_t br__ranges_take(br__ranges *r, int32_t n)
{
    for (int32_t i = 0; i < r->nfree; i++) {
        if (r->free[i].n >= n) {
            int32_t at = r->free[i].at;
            r->free[i].at += n;
            r->free[i].n -= n;
            if (!r->free[i].n) {
                memmove(r->free + i, r->free + i + 1, (size_t)(r->nfree - i - 1) * sizeof *r->free);
                r->nfree--;
            }
            return at;
        }
    }
    return -1;
}

static void br__ranges_give(br__ranges *r, int32_t at, int32_t n)
{
    if (n <= 0) return;
    int32_t i = 0;
    while (i < r->nfree && r->free[i].at < at) i++;
    b32 left = i > 0 && r->free[i - 1].at + r->free[i - 1].n == at;
    b32 right = i < r->nfree && at + n == r->free[i].at;
    if (left && right) {
        r->free[i - 1].n += n + r->free[i].n;
        memmove(r->free + i, r->free + i + 1, (size_t)(r->nfree - i - 1) * sizeof *r->free);
        r->nfree--;
    } else if (left) {
        r->free[i - 1].n += n;
    } else if (right) {
        r->free[i].at = at;
        r->free[i].n += n;
    } else if (r->nfree < r->cap) {
        memmove(r->free + i + 1, r->free + i, (size_t)(r->nfree - i) * sizeof *r->free);
        r->free[i].at = at;
        r->free[i].n = n;
        r->nfree++;
    }   // else: the range is lost (a fragmented buffer leaks, never corrupts)
}

// A view's CPU side; its GPU side is in the backend.
struct br__vgl;
struct br__view {
    br_viewdesc     d;
    br_camera       cam;            // as shown
    br_camera       cam_from, cam_to;
    double          glide_t0;
    float           glide;          // seconds, 0 none
    br_camera       drawn_cam;
    uint64_t        drawn_version;
    b32             ever;           // drawn at least once
    b32             warming;        // br_view_warm said not yet: br_draw previews
    b32             previewed;      // the last picture drawn was a preview
    b32             preview_now;    // (inside br_draw: this frame is one)
    b32             preview_ready;  // br_view_warm found the preview's programs built
    int32_t         refine;         // refinement frames done (0: none)
    br_hookfn       hook[BR_NHOOKS];
    void           *hookctx[BR_NHOOKS];
    br_camera      *path;           // camera path keys (engine heap), or null
    float          *path_t;
    int32_t         path_n, path_loop;
    double          path_t0;
    br_stats        st;
    struct br__vgl *g;
};

// Backend entry points (defined in the Backend section).
static b32  br__gl_init(br_engine *);
static b32  br__gl_here(br_engine *, char const *what);
static void br__gl_free(br_engine *);
static void br__gl_mesh(br_engine *, br__vtx const *, int32_t vfirst, int32_t nv,
                        uint32_t const *idx, int32_t ifirst, int32_t ni, b32 lines);
static b32  br__gl_tex(br_engine *, int32_t cls, int32_t layer, int32_t srgb, uint8_t const *rgba);
static void br__gl_view_free(br_engine *, br__view *);
static void br__gl_bake_now(br_engine *);
static void br__gl_env_set(br_engine *);
static int32_t br__gl_draw(br_engine *, br__view *);
static int32_t br__gl_read(br_engine *, br__view *, uint8_t *rgba);
static int32_t br__gl_read_begin(br_engine *, br__view *);
static int32_t br__gl_read_end(br_engine *, br__view *, uint8_t *rgba);
static b32 br__gl_read_busy(br_engine *, br__view *);
static uint32_t br__gl_view_texture(br__view *);

static int32_t const br__tex_sizes[4] = {256, 512, 1024, 2048};

static br_desc br__desc_defaults(br_desc const *in)
{
    br_desc d;
    memset(&d, 0, sizeof d);
    if (in) d = *in;
    if (d.max_nodes <= 0) d.max_nodes = 16384;
    if (d.max_meshes <= 0) d.max_meshes = 1024;
    if (d.max_materials <= 0) d.max_materials = 1024;
    if (d.max_textures <= 0) d.max_textures = 256;
    if (d.max_lights <= 0) d.max_lights = 256;
    if (d.max_views <= 0) d.max_views = 8;
    if (d.max_motions <= 0) d.max_motions = 4096;
    if (d.max_keys <= 0) d.max_keys = 65536;
    if (d.max_shaders <= 0) d.max_shaders = 32;
    if (d.vertex_bytes <= 0) d.vertex_bytes = 64 << 20;
    if (d.index_bytes <= 0) d.index_bytes = 32 << 20;
    d.max_nodes = BR__MIN(d.max_nodes + 1, 1 << 20);
    d.max_meshes = BR__MIN(d.max_meshes + 1, 65535);
    d.max_materials = BR__MIN(d.max_materials + 1, 65535);
    d.max_shaders = BR__MIN(d.max_shaders + 1, 32);
    d.max_lights += 1;
    d.max_views += 1;
    d.max_textures = BR__MIN(d.max_textures, 2048);
    d.max_motions = BR__MIN(d.max_motions, 1 << 20);
    return d;
}

ptrdiff_t br_footprint(br_desc const *in)
{
    br_desc d = br__desc_defaults(in);
    iz N = d.max_nodes, al = 64;   // alignment slack per array
    // every node column br_new allocates, by element size
    iz per_node = 3 * 4 + 2 * (iz)sizeof(br_v3) + (iz)sizeof(br_quat) + (iz)sizeof(br_v4) + 48 + 2 * (iz)sizeof(br_v3) +
                  2 * 4 + 3 * 4 + BR_NCHANNELS * 4 + 3 + 4 + 2 * 4 + (iz)sizeof(br__ginst) + 4 + 4 + 2 + 1 + 4 +
                  (iz)sizeof(br__dhot) + 2 * 4;
    iz blocks = (N / 64 + 1) * (2 * (iz)sizeof(br_v3) + 1);
    iz motions = (iz)d.max_motions * ((iz)sizeof(br__motion) + 8);
    iz pools = ((iz)d.max_meshes * ((iz)sizeof(br__mesh) + 8) + (iz)d.max_materials * ((iz)sizeof(br__mat) + 8) +
                ((iz)d.max_textures * 4 + 1) * ((iz)sizeof(br__tex) + 8) + (iz)d.max_shaders * ((iz)sizeof(br__shaderent) + 8) +
                (iz)d.max_lights * ((iz)sizeof(br__light) + 8) + (iz)d.max_views * ((iz)sizeof(br__view *) + 8) +
                256 * ((iz)sizeof(br__anim) + 8) + 4 * (iz)d.max_textures * 4);
    iz ranges = 3 * 4096 * (iz)sizeof(br__range);
    return (iz)sizeof(br_engine) + N * per_node + blocks + motions + (iz)d.max_keys * 4 + pools + ranges + 64 * al;
}

br_engine *br_new(br_arena *a, br_desc const *din, br_host const *host)
{
    if (!a) return 0;
    br_engine *e = BR__NEW(a, br_engine, 1);
    if (!e) return 0;
    e->arena = a;
    if (host) e->host = *host;
    e->d = br__desc_defaults(din);
    int32_t N = e->d.max_nodes;
    b32 ok = br__pool_init(a, &e->nodes, N);
    e->parent = BR__NEW(a, int32_t, N);
    e->child = BR__NEW(a, int32_t, N);
    e->sibling = BR__NEW(a, int32_t, N);
    e->pos = BR__NEW(a, br_v3, N);
    e->scl = BR__NEW(a, br_v3, N);
    e->rot = BR__NEW(a, br_quat, N);
    e->tint = BR__NEW(a, br_v4, N);
    e->world = (float (*)[12])br_alloc(a, (iz)N * 48, 16);
    e->wlo = BR__NEW(a, br_v3, N);
    e->whi = BR__NEW(a, br_v3, N);
    e->mesh = BR__NEW(a, int32_t, N);
    e->mat = BR__NEW(a, int32_t, N);
    e->flags = BR__NEW(a, uint32_t, N);
    e->layers = BR__NEW(a, uint32_t, N);
    e->user = BR__NEW(a, uint32_t, N);
    e->motion = (int32_t (*)[BR_NCHANNELS])br_alloc(a, (iz)N * BR_NCHANNELS * 4, 4);
    e->dirty = BR__NEW(a, uint8_t, N);
    e->wdirty = BR__NEW(a, uint8_t, N);
    e->mver = BR__NEW(a, uint32_t, N);
    e->hidden = BR__NEW(a, uint8_t, N);
    e->order = BR__NEW(a, int32_t, N);
    e->bfs = BR__NEW(a, int32_t, N);
    e->ginst = (br__ginst *)br_alloc(a, (iz)N * (iz)sizeof(br__ginst), 16);
    e->drawable = BR__NEW(a, uint32_t, N);
    e->dpos = BR__NEW(a, int32_t, N);
    e->blo = BR__NEW(a, br_v3, N / 64 + 1);
    e->bhi = BR__NEW(a, br_v3, N / 64 + 1);
    e->bdirty = BR__NEW(a, uint8_t, N / 64 + 1);
    e->pipe = BR__NEW(a, uint16_t, N);
    e->caster = BR__NEW(a, uint8_t, N);
    e->mkey = BR__NEW(a, uint32_t, N);
    e->dhot = BR__NEW(a, br__dhot, N);
    int32_t M = e->d.max_motions;
    e->mo = BR__NEW(a, br__motion, M);
    e->mofree = BR__NEW(a, int32_t, M);
    e->active = BR__NEW(a, int32_t, M);
    e->keys = BR__NEW(a, float, e->d.max_keys);
    ok = ok && e->parent && e->child && e->sibling && e->pos && e->scl && e->rot && e->tint && e->world &&
         e->wlo && e->whi && e->mesh && e->mat && e->flags && e->layers && e->user && e->motion &&
         e->dirty && e->wdirty && e->mver && e->hidden && e->order && e->bfs && e->ginst && e->drawable && e->dpos && e->blo && e->bhi && e->bdirty && e->pipe && e->caster && e->mkey && e->dhot && e->mo &&
         e->mofree && e->active && e->keys;
    ok = ok && br__pool_init(a, &e->meshes, e->d.max_meshes) && br__pool_init(a, &e->mats, e->d.max_materials) &&
         br__pool_init(a, &e->texs, e->d.max_textures * 4 + 1) && br__pool_init(a, &e->shaders, e->d.max_shaders) &&
         br__pool_init(a, &e->lights, e->d.max_lights) && br__pool_init(a, &e->views, e->d.max_views) &&
         br__pool_init(a, &e->anims, 256);
    e->meshv = BR__NEW(a, br__mesh, e->d.max_meshes);
    e->matv = BR__NEW(a, br__mat, e->d.max_materials);
    e->texv = BR__NEW(a, br__tex, e->d.max_textures * 4 + 1);
    e->shaderv = BR__NEW(a, br__shaderent, e->d.max_shaders);
    e->lightv = BR__NEW(a, br__light, e->d.max_lights);
    e->viewv = BR__NEW(a, br__view *, e->d.max_views);
    e->animv = BR__NEW(a, br__anim, 256);
    for (int c = 0; c < 4; c++) e->layer_free[c] = BR__NEW(a, int32_t, e->d.max_textures);
    ok = ok && e->meshv && e->matv && e->texv && e->shaderv && e->lightv && e->viewv && e->animv &&
         e->layer_free[0] && e->layer_free[1] && e->layer_free[2] && e->layer_free[3];
    br__ranges_init(a, &e->vranges, (int32_t)BR__MIN(e->d.vertex_bytes / 32, 0x7fffffff), 4096);
    br__ranges_init(a, &e->iranges, (int32_t)BR__MIN(e->d.index_bytes / 4, 0x7fffffff), 4096);
    br__ranges_init(a, &e->kranges, e->d.max_keys, 4096);
    e->heap.b = BR__NEW(a, br__fblock, 4096);
    e->heap.cap = e->heap.b ? 4096 : 0;
    ok = ok && e->vranges.free && e->iranges.free && e->kranges.free;
#ifdef BRAYER_WEB
    e->restorable = e->d.restorable >= 0;
#else
    e->restorable = e->d.restorable > 0;
#endif
    e->restorable = e->restorable && e->host.glproc;
    if (!ok) {
        br__diag(e, BR_D_OOM, "br_new: the arena cannot hold the engine (see br_footprint)");
        return 0;
    }
    // slot 0 of every node column: the world itself (identity, never drawn)
    for (int32_t i = 0; i < N; i++) {
        for (int c = 0; c < BR_NCHANNELS; c++) e->motion[i][c] = -1;
        e->parent[i] = e->child[i] = e->sibling[i] = -1;
    }
    e->world[0][0] = e->world[0][5] = e->world[0][10] = 1;
    e->ginst_lo = N;
    e->ginst_hi = 0;
    e->version = 1;
    e->wake = BR__INF;
    br_envdesc env;
    memset(&env, 0, sizeof env);
    br_env_set(e, &env);
    if (e->host.glproc) {
        if (!br__gl_init(e)) {
            br__diag(e, BR_D_GL, BR__ES ? "br_new: OpenGL ES 3.0 or WebGL 2 (with color buffer float) is needed; drawing is off"
                                        : "br_new: OpenGL 4.5 core is needed; drawing is off");
            e->gl = 0;
        }
    }
    return e;
}

void br_free(br_engine *e)
{
    if (!e) return;
    for (int32_t i = 1; i <= e->views.hi; i++)
        if ((e->views.gen[i] & 1) && e->viewv[i]) br__gl_view_free(e, e->viewv[i]);
    br__gl_free(e);
}

void br_clock_set(br_engine *e, double (*clock)(void *), void *ctx)
{
    if (!e) return;
    e->clock = clock;
    e->clockctx = ctx;
}

static double br__ms(br_engine *e)
{
    return e->clock ? e->clock(e->clockctx) * 1000 : 0;
}

// ----------------------------------------------------------------------
// Meshes
// ----------------------------------------------------------------------

static uint32_t br__pack1010102(float x, float y, float z, float w)
{
    int32_t ix = (int32_t)lrintf(BR__CLAMP(x, -1.0f, 1.0f) * 511);
    int32_t iy = (int32_t)lrintf(BR__CLAMP(y, -1.0f, 1.0f) * 511);
    int32_t iz_ = (int32_t)lrintf(BR__CLAMP(z, -1.0f, 1.0f) * 511);
    int32_t iw = w < 0 ? -1 : 1;
    return ((uint32_t)ix & 0x3ff) | ((uint32_t)iy & 0x3ff) << 10 | ((uint32_t)iz_ & 0x3ff) << 20 | ((uint32_t)iw & 3) << 30;
}

static br_mesh br__mesh_make(br_engine *e, br_meshdata const *md, br_v3 *kp, uint32_t *ki, b32 reserved, int32_t vcap, int32_t icap,
                             br__vtx *kv, uint32_t *kix);

br_mesh br_mesh_make(br_engine *e, br_meshdata const *md)
{
    return br__mesh_make(e, md, 0, 0, 0, 0, 0, 0, 0);
}

// kp and ki: the kept geometry, reserved by a caller that builds the data
// in the arena itself (shapes), so its own reset does not free them.
// kv and kix: the restorable copy (br_desc.restorable), reserved the
// same way (onv and ni long), or made here when not reserved.
static br_mesh br__mesh_make(br_engine *e, br_meshdata const *md, br_v3 *kp, uint32_t *ki, b32 reserved, int32_t vcap, int32_t icap,
                             br__vtx *kv, uint32_t *kix)
{
    br_mesh none = {0};
    if (!e || !md || !md->positions || md->nvertices <= 0 || md->nindices < 0 ||
        (md->nindices && !md->indices) || md->nvertices > (1 << 26) || md->nindices > (1 << 28)) {
        br__diag(e, BR_D_ARG, "br_mesh_make: bad mesh data");
        return none;
    }
    b32 lines = (md->flags & BR_MESH_LINES) != 0;
    int32_t prim = lines ? 2 : 3;
    int32_t nv = md->nvertices;
    int32_t ni = md->nindices ? md->nindices : nv;
    ni -= ni % prim;
    if (ni <= 0) {
        br__diag(e, BR_D_ARG, "br_mesh_make: no whole primitive");
        return none;
    }
    for (int32_t i = 0; i < md->nindices; i++) {
        if (md->indices[i] >= (uint32_t)nv) {
            br__diag(e, BR_D_ARG, "br_mesh_make: index out of range");
            return none;
        }
    }
    b32 flat = (md->flags & BR_MESH_FLAT) && !lines;
    int32_t onv = flat ? ni : nv;   // flat: one vertex per corner
    int32_t s = br__pool_take(&e->meshes);
    if (s < 0) {
        br__diag(e, BR_D_FULL, "br_mesh_make: max_meshes reached");
        return none;
    }
    int32_t vfirst = br__ranges_take(&e->vranges, onv);
    int32_t ifirst = br__ranges_take(&e->iranges, ni);
    if (vfirst < 0 || ifirst < 0) {
        if (vfirst >= 0) br__ranges_give(&e->vranges, vfirst, onv);
        if (ifirst >= 0) br__ranges_give(&e->iranges, ifirst, ni);
        br__pool_give(&e->meshes, s);
        br__diag(e, BR_D_FULL, "br_mesh_make: geometry buffers full (vertex_bytes, index_bytes)");
        return none;
    }
    br__mesh *m = &e->meshv[s];
    memset(m, 0, sizeof *m);
    m->vfirst = vfirst;
    m->vcount = onv;
    m->ifirst = ifirst;
    m->icount = ni;
    m->lines = lines;
    br_mark mk = br_save(e->arena);
    // Work arrays come from the engine arena's free space and are given
    // back after; what is kept for picking is allocated first.
    b32 keep = !e->d.no_pick_geometry && !lines && !(md->flags & BR_MESH_NOPICK);
    if (!keep) kp = 0, ki = 0;
    if (keep && !reserved) {
        kp = (br_v3 *)br__heap_alloc(e->arena, &e->heap, (iz)onv * (iz)sizeof(br_v3));
        ki = (uint32_t *)br__heap_alloc(e->arena, &e->heap, (iz)ni * 4);
        if (!kp || !ki) {   // no room to keep a copy: the mesh draws but is not picked
            br__heap_free(&e->heap, kp, (iz)onv * (iz)sizeof(br_v3));
            br__heap_free(&e->heap, ki, (iz)ni * 4);
            kp = 0;
            ki = 0;
        }
        mk = br_save(e->arena);
    }
    if (e->restorable && !reserved) {
        kv = (br__vtx *)br__heap_alloc(e->arena, &e->heap, (iz)onv * (iz)sizeof(br__vtx));
        kix = (uint32_t *)br__heap_alloc(e->arena, &e->heap, (iz)ni * 4);
        mk = br_save(e->arena);
    }
    if (!kv || !kix) {   // no room to keep (said by br_gpu_restore, which then cannot restore this one)
        if (!reserved) {
            br__heap_free(&e->heap, kv, (iz)onv * (iz)sizeof(br__vtx));
            br__heap_free(&e->heap, kix, (iz)ni * 4);
        }
        kv = 0;
        kix = 0;
    }
    br__vtx *vt = BR__NEW(e->arena, br__vtx, onv);
    uint32_t *ix = BR__NEW(e->arena, uint32_t, ni);
    br_v3 *nrm = BR__NEW(e->arena, br_v3, onv);
    br_v3 *tan = BR__NEW(e->arena, br_v3, onv);
    br_v3 *bit = BR__NEW(e->arena, br_v3, onv);
    if (!vt || !ix || !nrm || !tan || !bit) {
        br_reset(e->arena, mk);
        if (!reserved) {   // a reservation is the caller's to give back
            br__heap_free(&e->heap, kp, (iz)onv * (iz)sizeof(br_v3));
            br__heap_free(&e->heap, ki, (iz)ni * 4);
            br__heap_free(&e->heap, kv, (iz)onv * (iz)sizeof(br__vtx));
            br__heap_free(&e->heap, kix, (iz)ni * 4);
        }
        br__ranges_give(&e->vranges, vfirst, onv);
        br__ranges_give(&e->iranges, ifirst, ni);
        br__pool_give(&e->meshes, s);
        br__diag(e, BR_D_OOM, "br_mesh_make: no room for the mesh's work arrays");
        return none;
    }
    // corner c of the output reads source vertex src(c)
#define BR__SRC(c) (flat ? (md->indices ? md->indices[c] : (uint32_t)(c)) : (uint32_t)(c))
    br_v3 lo = br__v3(1e30f, 1e30f, 1e30f), hi = br__v3(-1e30f, -1e30f, -1e30f);
    for (int32_t c = 0; c < onv; c++) {
        uint32_t v = BR__SRC(c);
        br_v3 p = md->positions[v];
        if (!(p.x == p.x && p.y == p.y && p.z == p.z)) p = br__v3(0, 0, 0);   // NaN
        vt[c].pos[0] = p.x; vt[c].pos[1] = p.y; vt[c].pos[2] = p.z;
        lo = br__vmin(lo, p);
        hi = br__vmax(hi, p);
        if (md->uvs) { vt[c].uv[0] = md->uvs[v].x; vt[c].uv[1] = md->uvs[v].y; }
        vt[c].col = md->colors ? md->colors[v] : 0xffffffffu;
        if (kp) kp[c] = p;
    }
    for (int32_t i = 0; i < ni; i++)
        ix[i] = flat ? (uint32_t)i : (md->indices ? md->indices[i] : (uint32_t)i);
    if (!lines) {
        // normals: given, or area-weighted face normals summed per vertex
        b32 given = md->normals && !flat;
        for (int32_t t = 0; t + 2 < ni; t += 3) {
            uint32_t a = ix[t], b = ix[t + 1], c = ix[t + 2];
            br_v3 pa = br__v3(vt[a].pos[0], vt[a].pos[1], vt[a].pos[2]);
            br_v3 pb = br__v3(vt[b].pos[0], vt[b].pos[1], vt[b].pos[2]);
            br_v3 pc = br__v3(vt[c].pos[0], vt[c].pos[1], vt[c].pos[2]);
            br_v3 e1 = br__sub(pb, pa), e2 = br__sub(pc, pa);
            if (!given) {
                br_v3 fn = br__cross(e1, e2);
                nrm[a] = br__add(nrm[a], fn);
                nrm[b] = br__add(nrm[b], fn);
                nrm[c] = br__add(nrm[c], fn);
            }
            if (md->uvs && !md->tangents) {
                float u1 = vt[b].uv[0] - vt[a].uv[0], v1 = vt[b].uv[1] - vt[a].uv[1];
                float u2 = vt[c].uv[0] - vt[a].uv[0], v2 = vt[c].uv[1] - vt[a].uv[1];
                float det = u1 * v2 - u2 * v1;
                if (fabsf(det) > 1e-20f) {
                    float r = 1 / det;
                    br_v3 sd = br__mul(br__sub(br__mul(e1, v2), br__mul(e2, v1)), r);
                    br_v3 td = br__mul(br__sub(br__mul(e2, u1), br__mul(e1, u2)), r);
                    tan[a] = br__add(tan[a], sd); tan[b] = br__add(tan[b], sd); tan[c] = br__add(tan[c], sd);
                    bit[a] = br__add(bit[a], td); bit[b] = br__add(bit[b], td); bit[c] = br__add(bit[c], td);
                }
            }
        }
        for (int32_t c = 0; c < onv; c++) {
            br_v3 n = given ? md->normals[c] : nrm[c];
            n = br__norm(n);
            if (n.x == 0 && n.y == 0 && n.z == 0) n = br__v3(0, 1, 0);
            vt[c].nrm = br__pack1010102(n.x, n.y, n.z, 1);
            br_v4 t4;
            if (md->tangents && !flat) {
                t4 = md->tangents[c];
            } else {
                br_v3 t = br__sub(tan[c], br__mul(n, br__dot(n, tan[c])));   // Gram-Schmidt
                t = br__norm(t);
                if (t.x == 0 && t.y == 0 && t.z == 0) t = br__norm(br__cross(fabsf(n.y) < 0.99f ? br__v3(0, 1, 0) : br__v3(1, 0, 0), n));
                float w = br__dot(br__cross(n, t), bit[c]) < 0 ? -1.0f : 1.0f;
                t4 = br__v4(t.x, t.y, t.z, w);
            }
            vt[c].tan = br__pack1010102(t4.x, t4.y, t4.z, t4.w);
        }
    } else {
        for (int32_t c = 0; c < onv; c++) vt[c].nrm = br__pack1010102(0, 1, 0, 1), vt[c].tan = vt[c].nrm;
    }
#undef BR__SRC
    if (kp) memcpy(ki, ix, (size_t)ni * 4);
    // lines read absolute indices; so do all meshes in the GLES3 profile,
    // which has no base vertex
    if (lines || BR__ES) for (int32_t i = 0; i < ni; i++) ix[i] += (uint32_t)vfirst;
    m->lo = lo;
    m->hi = hi;
    m->cpu_pos = kp;
    m->cpu_idx = ki;
    m->cpu_vcap = reserved ? vcap : onv;
    m->cpu_icap = reserved ? icap : ni;
    if (kv) {   // restorable: the GPU form, kept
        memcpy(kv, vt, (size_t)onv * sizeof *vt);
        memcpy(kix, ix, (size_t)ni * 4);
        m->keep_v = kv;
        m->keep_i = kix;
    }
    if (e->gl && br__gl_here(e, "br_mesh_make")) br__gl_mesh(e, vt, vfirst, onv, ix, ifirst, ni, lines);
    br_reset(e->arena, mk);
    br_mesh h = {br__handle(&e->meshes, s)};
    return h;
}

void br_mesh_drop(br_engine *e, br_mesh mh)
{
    int32_t s = br__res(e, &e->meshes, mh.id, "br_mesh_drop: stale mesh");
    if (s < 0) return;
    br__mesh *m = &e->meshv[s];
    br__ranges_give(&e->vranges, m->vfirst, m->vcount);
    br__ranges_give(&e->iranges, m->ifirst, m->icount);
    // nodes drawing it stop drawing (their slot is checked against the pool)
    for (int32_t i = 1; i <= e->nodes.hi; i++)
        if ((e->nodes.gen[i] & 1) && e->mesh[i] == s) e->mesh[i] = 0;
    if (m->bvh) {
        int32_t nt = m->icount / 3;
        br__heap_free(&e->heap, m->bvh->tri, (iz)nt * 4);
        br__heap_free(&e->heap, m->bvh->n, (iz)nt * 2 * (iz)sizeof(br__bnode));
        br__heap_free(&e->heap, m->bvh, (iz)sizeof(br__bvh));
    }
    if (m->cpu_pos) br__heap_free(&e->heap, m->cpu_pos, (iz)m->cpu_vcap * (iz)sizeof(br_v3));
    if (m->cpu_idx) br__heap_free(&e->heap, m->cpu_idx, (iz)m->cpu_icap * 4);
    if (m->keep_v) br__heap_free(&e->heap, m->keep_v, (iz)m->vcount * (iz)sizeof(br__vtx));
    if (m->keep_i) br__heap_free(&e->heap, m->keep_i, (iz)m->icount * 4);
    memset(m, 0, sizeof *m);
    e->drawable_dirty = 1;
    e->version++;
    br__pool_give(&e->meshes, s);
}

void br_mesh_bounds(br_engine *e, br_mesh mh, br_v3 *lo, br_v3 *hi)
{
    int32_t s = br__res(e, &e->meshes, mh.id, "br_mesh_bounds: stale mesh");
    br_v3 z = br__v3(0, 0, 0);
    if (lo) *lo = s < 0 ? z : e->meshv[s].lo;
    if (hi) *hi = s < 0 ? z : e->meshv[s].hi;
}

// Shapes. A generator writes a shape's vertices and triangles into a
// br__shape; given null arrays it only counts them, so the sizes are known
// exactly before anything is allocated. The tests call the generators
// directly to check their normals against the analytic surface.
typedef struct {
    br_v3 *p, *n;
    br_v2 *uv;
    uint32_t *ix;
    int32_t nv, ni;
} br__shape;

static void br__sv(br__shape *s, br_v3 p, br_v3 n, float u, float v)
{
    if (s->p) {
        s->p[s->nv] = p;
        s->n[s->nv] = n;
        s->uv[s->nv].x = u;
        s->uv[s->nv].y = v;
    }
    s->nv++;
}

// A triangle, counter-clockwise seen from outside (from where its normal
// points): back faces are culled, so a shape wound the other way shows
// its inside.
static void br__st(br__shape *s, uint32_t a, uint32_t b, uint32_t c)
{
    if (s->ix) {
        s->ix[s->ni] = a;
        s->ix[s->ni + 1] = b;
        s->ix[s->ni + 2] = c;
    }
    s->ni += 3;
}

static void br__gen_box(br__shape *s, br_v3 size)
{
    br_v3 h = br__mul(size, 0.5f);
    for (int f = 0; f < 6; f++) {
        int ax = f / 2;
        float sg = (f & 1) ? -1.0f : 1.0f;
        float n[3] = {0, 0, 0}, u[3] = {0, 0, 0}, v[3] = {0, 0, 0};
        n[ax] = sg;
        u[(ax + 1) % 3] = 1;   // a right-handed frame per face
        v[(ax + 2) % 3] = 1;
        if (sg < 0) { float t[3]; memcpy(t, u, sizeof t); memcpy(u, v, sizeof u); memcpy(v, t, sizeof v); }
        uint32_t b = (uint32_t)s->nv;
        for (int k = 0; k < 4; k++) {
            float a = (k == 1 || k == 2) ? 1.0f : -1.0f, c = (k >= 2) ? 1.0f : -1.0f;
            br_v3 p = br__v3((n[0] + a * u[0] + c * v[0]) * h.x, (n[1] + a * u[1] + c * v[1]) * h.y, (n[2] + a * u[2] + c * v[2]) * h.z);
            br__sv(s, p, br__v3(n[0], n[1], n[2]), (a + 1) / 2, 1 - (c + 1) / 2);
        }
        br__st(s, b, b + 1, b + 2);
        br__st(s, b, b + 2, b + 3);
    }
}

static void br__gen_sphere(br__shape *s, float r, int32_t detail)
{
    int32_t seg = detail > 2 ? BR__MIN(detail, 512) : 32, rings = BR__MAX(seg / 2, 2);
    for (int32_t j = 0; j <= rings; j++) {
        float th = BR__PI * (float)j / (float)rings;
        for (int32_t i = 0; i <= seg; i++) {
            float ph = 2 * BR__PI * (float)i / (float)seg;
            br_v3 n = br__v3(sinf(th) * sinf(ph), cosf(th), sinf(th) * cosf(ph));
            br__sv(s, br__mul(n, r), n, (float)i / (float)seg, (float)j / (float)rings);
        }
    }
    for (int32_t j = 0; j < rings; j++)
        for (int32_t i = 0; i < seg; i++) {
            uint32_t a = (uint32_t)(j * (seg + 1) + i), b = a + (uint32_t)seg + 1;
            if (j > 0) br__st(s, a, b, a + 1);
            if (j < rings - 1) br__st(s, a + 1, b, b + 1);
        }
}

// A cylinder or a cone about +y, standing on y = 0.
static void br__gen_lathe(br__shape *s, float r, float h, int32_t detail, b32 cone)
{
    int32_t seg = detail > 2 ? BR__MIN(detail, 512) : 32;
    float slope = cone ? r / h : 0;
    for (int32_t i = 0; i <= seg; i++) {
        float ph = 2 * BR__PI * (float)i / (float)seg, sx = sinf(ph), cz = cosf(ph);
        br_v3 n = br__norm(br__v3(sx, slope, cz));
        br__sv(s, br__v3(sx * r, 0, cz * r), n, (float)i / (float)seg, 1);
        if (cone) {   // the apex of triangle i: the normal halfway across it
            float pm = ph + BR__PI / (float)seg;
            br__sv(s, br__v3(0, h, 0), br__norm(br__v3(sinf(pm), slope, cosf(pm))), ((float)i + 0.5f) / (float)seg, 0);
        } else {
            br__sv(s, br__v3(sx * r, h, cz * r), n, (float)i / (float)seg, 0);
        }
    }
    for (int32_t i = 0; i < seg; i++) {
        uint32_t a = (uint32_t)(2 * i);
        br__st(s, a, a + 2, a + 1);
        if (!cone) br__st(s, a + 1, a + 2, a + 3);
    }
    for (int cap = 0; cap < (cone ? 1 : 2); cap++) {
        float y = cap ? h : 0, ny = cap ? 1.0f : -1.0f;
        uint32_t c = (uint32_t)s->nv;
        br__sv(s, br__v3(0, y, 0), br__v3(0, ny, 0), 0.5f, 0.5f);
        for (int32_t i = 0; i <= seg; i++) {
            float ph = 2 * BR__PI * (float)i / (float)seg;
            br__sv(s, br__v3(sinf(ph) * r, y, cosf(ph) * r), br__v3(0, ny, 0), 0.5f + 0.5f * sinf(ph), 0.5f + 0.5f * cosf(ph));
        }
        for (int32_t i = 0; i < seg; i++) {
            if (cap) br__st(s, c, c + 1 + (uint32_t)i, c + 2 + (uint32_t)i);
            else br__st(s, c, c + 2 + (uint32_t)i, c + 1 + (uint32_t)i);
        }
    }
}

static void br__gen_plane(br__shape *s, float w, float d)
{
    br_v3 up = br__v3(0, 1, 0);
    br__sv(s, br__v3(-w / 2, 0, d / 2), up, 0, w > 0 ? d : 1);
    br__sv(s, br__v3(w / 2, 0, d / 2), up, w, d);
    br__sv(s, br__v3(w / 2, 0, -d / 2), up, w, 0);
    br__sv(s, br__v3(-w / 2, 0, -d / 2), up, 0, 0);
    br__st(s, 0, 1, 2);
    br__st(s, 0, 2, 3);
}

static void br__gen_torus(br__shape *s, float R, float r, int32_t detail)
{
    int32_t seg = detail > 2 ? BR__MIN(detail, 512) : 48, tube = BR__MAX(seg / 2, 3);
    for (int32_t i = 0; i <= seg; i++) {
        float a = 2 * BR__PI * (float)i / (float)seg;
        br_v3 c = br__v3(sinf(a) * R, 0, cosf(a) * R);
        for (int32_t j = 0; j <= tube; j++) {
            float b = 2 * BR__PI * (float)j / (float)tube;
            br_v3 n = br__v3(sinf(a) * cosf(b), sinf(b), cosf(a) * cosf(b));
            br__sv(s, br__add(c, br__mul(n, r)), n, (float)i / (float)seg, (float)j / (float)tube);
        }
    }
    // i runs east round the ring, j up over the tube: (i, j), (i + 1, j),
    // (i, j + 1) is counter-clockwise from outside. (Before 1.4 the order
    // was reversed, so the torus showed the inside of its far wall.)
    for (int32_t i = 0; i < seg; i++)
        for (int32_t j = 0; j < tube; j++) {
            uint32_t a = (uint32_t)(i * (tube + 1) + j), b = a + (uint32_t)tube + 1;
            br__st(s, a, b, a + 1);
            br__st(s, a + 1, b, b + 1);
        }
}

enum { BR__BOX, BR__SPHERE, BR__CYLINDER, BR__CONE, BR__PLANE, BR__TORUS };
// a: the box's size; sphere (radius); cylinder, cone (radius, height);
// plane (width, depth); torus (radius, tube).
static void br__shape_gen(br__shape *s, int32_t kind, br_v3 a, int32_t detail)
{
    switch (kind) {
    case BR__BOX:      br__gen_box(s, a); break;
    case BR__SPHERE:   br__gen_sphere(s, a.x, detail); break;
    case BR__CYLINDER: br__gen_lathe(s, a.x, a.y, detail, 0); break;
    case BR__CONE:     br__gen_lathe(s, a.x, a.y, detail, 1); break;
    case BR__PLANE:    br__gen_plane(s, a.x, a.y); break;
    default:           br__gen_torus(s, a.x, a.y, detail); break;
    }
}

// Counts, reserves the geometry kept for picking, then builds the work
// arrays in the arena's free space and gives them back after.
static br_mesh br__shape_mesh(br_engine *e, int32_t kind, br_v3 a, int32_t detail)
{
    br_mesh m = {0};
    if (!e) return m;
    br__shape s;
    memset(&s, 0, sizeof s);
    br__shape_gen(&s, kind, a, detail);
    int32_t nv = s.nv, ni = s.ni;
    br_v3 *kp = 0;
    uint32_t *ki = 0;
    br__vtx *kv = 0;
    uint32_t *kix = 0;
    if (!e->d.no_pick_geometry) {
        kp = (br_v3 *)br__heap_alloc(e->arena, &e->heap, (iz)nv * (iz)sizeof(br_v3));
        ki = (uint32_t *)br__heap_alloc(e->arena, &e->heap, (iz)ni * 4);
    }
    if (e->restorable) {
        kv = (br__vtx *)br__heap_alloc(e->arena, &e->heap, (iz)nv * (iz)sizeof(br__vtx));
        kix = (uint32_t *)br__heap_alloc(e->arena, &e->heap, (iz)ni * 4);
    }
    br_mark mk = br_save(e->arena);
    s.p = BR__NEW(e->arena, br_v3, nv);
    s.n = BR__NEW(e->arena, br_v3, nv);
    s.uv = BR__NEW(e->arena, br_v2, nv);
    s.ix = BR__NEW(e->arena, uint32_t, ni);
    if (s.p && s.n && s.uv && s.ix) {
        s.nv = s.ni = 0;
        br__shape_gen(&s, kind, a, detail);
        br_meshdata md;
        memset(&md, 0, sizeof md);
        md.positions = s.p;
        md.normals = s.n;
        md.uvs = s.uv;
        md.nvertices = nv;
        md.indices = s.ix;
        md.nindices = ni;
        m = br__mesh_make(e, &md, kp, ki, 1, nv, ni, kv, kix);
    } else {
        br__diag(e, BR_D_OOM, "br_mesh_make: no room for the shape");
    }
    if (!m.id || ((kv || kix) && !e->meshv[br__slot(&e->meshes, m.id)].keep_v)) {   // the reservation is not kept by a mesh: given back
        br__heap_free(&e->heap, kv, (iz)nv * (iz)sizeof(br__vtx));
        br__heap_free(&e->heap, kix, (iz)ni * 4);
    }
    if (!m.id) {
        br__heap_free(&e->heap, kp, (iz)nv * (iz)sizeof(br_v3));
        br__heap_free(&e->heap, ki, (iz)ni * 4);
    }
    br_reset(e->arena, mk);
    return m;
}

br_mesh br_box(br_engine *e, br_v3 size) { return br__shape_mesh(e, BR__BOX, size, 0); }
br_mesh br_sphere(br_engine *e, float r, int32_t d) { return br__shape_mesh(e, BR__SPHERE, br__v3(r, 0, 0), d); }
br_mesh br_cylinder(br_engine *e, float r, float h, int32_t d) { return br__shape_mesh(e, BR__CYLINDER, br__v3(r, h, 0), d); }
br_mesh br_cone(br_engine *e, float r, float h, int32_t d) { return br__shape_mesh(e, BR__CONE, br__v3(r, h, 0), d); }
br_mesh br_plane(br_engine *e, float w, float d) { return br__shape_mesh(e, BR__PLANE, br__v3(w, d, 0), 0); }
br_mesh br_torus(br_engine *e, float R, float r, int32_t d) { return br__shape_mesh(e, BR__TORUS, br__v3(R, r, 0), d); }

// ----------------------------------------------------------------------
// Textures, materials, shaders
// ----------------------------------------------------------------------

// Resamples src (sw x sh) to n x n: box filter when shrinking, bilinear
// when growing, per channel, in the bytes' own space.
static void br__resample(uint8_t const *src, int32_t sw, int32_t sh, uint8_t *dst, int32_t n)
{
    for (int32_t y = 0; y < n; y++) {
        float y0 = (float)y * (float)sh / (float)n, y1 = (float)(y + 1) * (float)sh / (float)n;
        for (int32_t x = 0; x < n; x++) {
            float x0 = (float)x * (float)sw / (float)n, x1 = (float)(x + 1) * (float)sw / (float)n;
            float acc[4] = {0, 0, 0, 0};
            if (x1 - x0 <= 1 && y1 - y0 <= 1) {
                float fx = (x0 + x1) / 2 - 0.5f, fy = (y0 + y1) / 2 - 0.5f;
                int32_t ix = (int32_t)floorf(fx), iy = (int32_t)floorf(fy);
                float tx = fx - (float)ix, ty = fy - (float)iy;
                for (int k = 0; k < 4; k++) {
                    int32_t xa = BR__CLAMP(ix, 0, sw - 1), xb = BR__CLAMP(ix + 1, 0, sw - 1);
                    int32_t ya = BR__CLAMP(iy, 0, sh - 1), yb = BR__CLAMP(iy + 1, 0, sh - 1);
                    float a = src[((iz)ya * sw + xa) * 4 + k], b = src[((iz)ya * sw + xb) * 4 + k];
                    float c = src[((iz)yb * sw + xa) * 4 + k], d = src[((iz)yb * sw + xb) * 4 + k];
                    acc[k] = (a + (b - a) * tx) * (1 - ty) + (c + (d - c) * tx) * ty;
                }
            } else {
                float wsum = 0;
                for (int32_t sy = (int32_t)y0; sy < (int32_t)ceilf(y1) && sy < sh; sy++) {
                    float wy = BR__MIN((float)sy + 1, y1) - BR__MAX((float)sy, y0);
                    for (int32_t sx = (int32_t)x0; sx < (int32_t)ceilf(x1) && sx < sw; sx++) {
                        float w = wy * (BR__MIN((float)sx + 1, x1) - BR__MAX((float)sx, x0));
                        for (int k = 0; k < 4; k++) acc[k] += w * src[((iz)sy * sw + sx) * 4 + k];
                        wsum += w;
                    }
                }
                for (int k = 0; k < 4; k++) acc[k] = wsum > 0 ? acc[k] / wsum : 0;
            }
            for (int k = 0; k < 4; k++) dst[((iz)y * n + x) * 4 + k] = (uint8_t)BR__CLAMP(acc[k] + 0.5f, 0.0f, 255.0f);
        }
    }
}

br_tex br_tex_make(br_engine *e, br_texdata const *td)
{
    br_tex none = {0};
    if (!e || !td || !td->rgba || td->width <= 0 || td->height <= 0 || td->width > 16384 || td->height > 16384) {
        br__diag(e, BR_D_ARG, "br_tex_make: bad texture data");
        return none;
    }
    int32_t big = BR__MAX(td->width, td->height), cls = 0;
    while (cls < 3 && br__tex_sizes[cls] < big) cls++;
    int32_t layer;
    if (e->nlayer_free[cls]) layer = e->layer_free[cls][--e->nlayer_free[cls]];
    else if (e->layers_used[cls] < e->d.max_textures) layer = e->layers_used[cls]++;
    else {
        br__diag(e, BR_D_FULL, "br_tex_make: max_textures reached in this size class");
        return none;
    }
    int32_t s = br__pool_take(&e->texs);
    if (s < 0) {
        e->layer_free[cls][e->nlayer_free[cls]++] = layer;
        br__diag(e, BR_D_FULL, "br_tex_make: too many textures");
        return none;
    }
    e->texv[s].cls = cls;
    e->texv[s].layer = layer;
    e->texv[s].srgb = td->srgb != 0;
    e->texv[s].keep = 0;
    int32_t n = br__tex_sizes[cls];
    if (e->restorable)   // the copy br_gpu_restore uploads (made before the work memory, so kept after it)
        e->texv[s].keep = (uint8_t *)br__heap_alloc(e->arena, &e->heap, (iz)n * n * 4);
    if (e->texv[s].keep && !(e->gl && br__gl_here(e, "br_tex_make")))
        br__resample(td->rgba, td->width, td->height, e->texv[s].keep, n);
    else if (e->gl && br__gl_here(e, "br_tex_make")) {
        br_mark mk = br_save(e->arena);
        uint8_t *px = e->texv[s].keep ? e->texv[s].keep : (uint8_t *)br_alloc(e->arena, (iz)n * n * 4, 16);
        b32 ok = px != 0;
        if (ok) {
            br__resample(td->rgba, td->width, td->height, px, n);
            ok = br__gl_tex(e, cls, layer, td->srgb != 0, px);
        }
        br_reset(e->arena, mk);
        if (!ok) {
            br__diag(e, BR_D_OOM, "br_tex_make: no room to resample or upload");
            br__heap_free(&e->heap, e->texv[s].keep, (iz)n * n * 4);
            e->texv[s].keep = 0;
            e->layer_free[cls][e->nlayer_free[cls]++] = layer;
            br__pool_give(&e->texs, s);
            return none;
        }
    }
    e->version++;
    br_tex h = {br__handle(&e->texs, s)};
    return h;
}

void br_tex_drop(br_engine *e, br_tex t)
{
    int32_t s = br__res(e, &e->texs, t.id, "br_tex_drop: stale texture");
    if (s < 0) return;
    int32_t c = e->texv[s].cls;
    e->layer_free[c][e->nlayer_free[c]++] = e->texv[s].layer;
    br__heap_free(&e->heap, e->texv[s].keep, (iz)br__tex_sizes[c] * br__tex_sizes[c] * 4);
    e->texv[s].keep = 0;
    br__pool_give(&e->texs, s);
    e->mats_dirty = 1;
    e->version++;
}

void br_tex_set(br_engine *e, br_tex t, br_texdata const *td)
{
    int32_t s = br__res(e, &e->texs, t.id, "br_tex_set: stale texture");
    if (s < 0) return;
    if (!td || !td->rgba || td->width <= 0 || td->height <= 0 || td->width > 16384 || td->height > 16384) {
        br__diag(e, BR_D_ARG, "br_tex_set: bad texture data");
        return;
    }
    br__tex *x = &e->texv[s];
    int32_t big = BR__MAX(td->width, td->height), cls = 0;
    while (cls < 3 && br__tex_sizes[cls] < big) cls++;
    if (cls != x->cls) {   // another size class: a layer there, the old one given back
        int32_t layer;
        if (e->nlayer_free[cls]) layer = e->layer_free[cls][--e->nlayer_free[cls]];
        else if (e->layers_used[cls] < e->d.max_textures) layer = e->layers_used[cls]++;
        else {
            br__diag(e, BR_D_FULL, "br_tex_set: max_textures reached in this size class");
            return;
        }
        e->layer_free[x->cls][e->nlayer_free[x->cls]++] = x->layer;
        br__heap_free(&e->heap, x->keep, (iz)br__tex_sizes[x->cls] * br__tex_sizes[x->cls] * 4);
        x->keep = 0;
        x->cls = cls;
        x->layer = layer;
        e->mats_dirty = 1;   // materials name the class and layer
    }
    int32_t n = br__tex_sizes[cls];
    if (e->restorable && !x->keep) x->keep = (uint8_t *)br__heap_alloc(e->arena, &e->heap, (iz)n * n * 4);
    br_mark mk = br_save(e->arena);
    uint8_t *px = x->keep ? x->keep : (uint8_t *)br_alloc(e->arena, (iz)n * n * 4, 16);
    if (px) br__resample(td->rgba, td->width, td->height, px, n);
    if (!px || (e->gl && br__gl_here(e, "br_tex_set") && !br__gl_tex(e, cls, x->layer, x->srgb, px)))
        br__diag(e, BR_D_OOM, "br_tex_set: no room to resample or upload");
    br_reset(e->arena, mk);
    e->mats_dirty = 1;
    e->version++;
}

br_matdesc br_mat_defaults(void)
{
    br_matdesc d;
    memset(&d, 0, sizeof d);
    d.color = br__v4(1, 1, 1, 1);
    d.roughness = 0.5f;
    d.reflectance = 0.5f;
    d.emissive_strength = 1;
    d.normal_scale = 1;
    d.occlusion_strength = 1;
    d.alpha_cutoff = 0.5f;
    d.tile = 1;
    d.line_width = 1.5f;
    return d;
}

// Zeros to defaults (see br_matdesc).
static br_matdesc br__matnorm(br_matdesc d)
{
    br_matdesc z = br_mat_defaults();
    if (d.color.x == 0 && d.color.y == 0 && d.color.z == 0 && d.color.w == 0) d.color = z.color;
    if (d.roughness <= 0) d.roughness = z.roughness;
    if (d.reflectance <= 0) d.reflectance = z.reflectance;
    if (d.emissive_strength == 0) d.emissive_strength = 1;
    if (d.normal_scale == 0) d.normal_scale = 1;
    if (d.occlusion_strength == 0) d.occlusion_strength = 1;
    if (d.alpha_cutoff <= 0) d.alpha_cutoff = z.alpha_cutoff;
    if (d.tile <= 0) d.tile = 1;
    if (d.line_width <= 0) d.line_width = z.line_width;
    return d;
}

static void br__mat_fill(br_engine *e, int32_t s, br_matdesc const *d)
{
    br__mat *m = &e->matv[s];
    m->d = br__matnorm(*d);
    int32_t sh = br__res(e, &e->shaders, d->shader.id, "material: stale shader");
    int32_t alpha = BR__CLAMP(d->alpha, 0, 2);
    m->pipe = alpha << 7 | (sh > 0 ? sh : 0) << 2 | ((d->flags & BR_MAT_DOUBLE_SIDED) ? 1 : 0);
    e->mats_dirty = 1;
    e->mat_version++;
    e->version++;
}

br_mat br_mat_make(br_engine *e, br_matdesc const *d)
{
    br_mat none = {0};
    if (!e) return none;
    br_matdesc def = br_mat_defaults();
    int32_t s = br__pool_take(&e->mats);
    if (s < 0) {
        br__diag(e, BR_D_FULL, "br_material: max_materials reached");
        return none;
    }
    br__mat_fill(e, s, d ? d : &def);
    br_mat h = {br__handle(&e->mats, s)};
    return h;
}

void br_mat_set(br_engine *e, br_mat m, br_matdesc const *d)
{
    int32_t s = br__res(e, &e->mats, m.id, "br_mat_set: stale material");
    if (s < 0 || !d) return;
    br__mat_fill(e, s, d);
    e->drawable_dirty = 1;
}

br_matdesc br_mat_get(br_engine *e, br_mat m)
{
    br_matdesc z;
    memset(&z, 0, sizeof z);
    int32_t s = br__res(e, &e->mats, m.id, "br_mat_get: stale material");
    return s < 0 ? z : e->matv[s].d;
}

void br_mat_drop(br_engine *e, br_mat m)
{
    int32_t s = br__res(e, &e->mats, m.id, "br_mat_drop: stale material");
    if (s < 0) return;
    for (int32_t i = 1; i <= e->nodes.hi; i++)
        if ((e->nodes.gen[i] & 1) && e->mat[i] == s) e->mat[i] = 0;
    br__pool_give(&e->mats, s);
    e->version++;
}

static br_str br__strdup(br_engine *e, br_str s)
{
    br_str r = {0, 0};
    if (s.len <= 0 || !s.data) return r;
    char *p = (char *)br__heap_alloc(e->arena, &e->heap, s.len + 1);
    if (!p) return r;
    memcpy(p, s.data, (size_t)s.len);
    r.data = p;
    r.len = s.len;
    return r;
}

static b32 br__has(br_str s, char const *word)
{
    iz n = (iz)strlen(word);
    for (iz i = 0; s.data && i + n <= s.len; i++)
        if (!memcmp(s.data + i, word, (size_t)n)) return 1;
    return 0;
}

// Whether a live material's code calls br_time(), found again only after
// something changed (an idle frame costs a comparison).
static b32 br__timed(br_engine *e)
{
    if (e->timed_version == e->version) return e->timed;
    e->timed = 0;
    for (int32_t m = 1; m <= e->mats.hi && !e->timed; m++) {
        if (!(e->mats.gen[m] & 1) || !e->matv[m].d.shader.id) continue;
        int32_t sh = br__slot(&e->shaders, e->matv[m].d.shader.id);
        e->timed = sh >= 0 && e->shaderv[sh].timed;
    }
    e->timed_version = e->version;
    return e->timed;
}

br_shader br_shader_make(br_engine *e, br_str surface, br_str vertex)
{
    br_shader none = {0};
    if (!e) return none;
    int32_t s = br__pool_take(&e->shaders);
    if (s < 0) {
        br__diag(e, BR_D_FULL, "br_shader_make: max_shaders reached");
        return none;
    }
    e->shaderv[s].surface = br__strdup(e, surface);
    e->shaderv[s].vertex = br__strdup(e, vertex);
    e->shaderv[s].timed = br__has(surface, "br_time") || br__has(vertex, "br_time");
    br_shader h = {br__handle(&e->shaders, s)};
    return h;
}

static void br__gl_forget_shader(br_engine *e, int32_t slot);

void br_shader_drop(br_engine *e, br_shader sh)
{
    int32_t s = br__res(e, &e->shaders, sh.id, "br_shader_drop: stale shader");
    if (s < 0) return;
    for (int32_t m = 1; m <= e->mats.hi; m++) {
        if (!(e->mats.gen[m] & 1) || e->matv[m].d.shader.id != sh.id) continue;
        br_matdesc d = e->matv[m].d;
        d.shader.id = 0;
        br__mat_fill(e, m, &d);
    }
    br__heap_free(&e->heap, (void *)e->shaderv[s].surface.data, e->shaderv[s].surface.len + 1);
    br__heap_free(&e->heap, (void *)e->shaderv[s].vertex.data, e->shaderv[s].vertex.len + 1);
    memset(&e->shaderv[s], 0, sizeof e->shaderv[s]);
    if (e->gl && br__gl_here(e, "br_shader_drop")) br__gl_forget_shader(e, s);
    br__pool_give(&e->shaders, s);
    e->drawable_dirty = 1;
    e->version++;
}

// ----------------------------------------------------------------------
// Nodes
// ----------------------------------------------------------------------

static void br__unlink(br_engine *e, int32_t s)
{
    int32_t p = e->parent[s];
    if (p < 0) return;
    int32_t *at = &e->child[p];
    while (*at >= 0 && *at != s) at = &e->sibling[*at];
    if (*at == s) *at = e->sibling[s];
    e->sibling[s] = -1;
    e->parent[s] = -1;
}

static void br__link(br_engine *e, int32_t s, int32_t p)
{
    e->parent[s] = p;
    e->sibling[s] = e->child[p];
    e->child[p] = s;
}

static void br__touch_node(br_engine *e, int32_t s)
{
    e->dirty[s] = 1;
    e->any_dirty = 1;
}

static uint32_t br__pack_unorm4(br_v4 c)
{
    uint32_t r = 0;
    float v[4] = {c.x, c.y, c.z, c.w};
    for (int k = 0; k < 4; k++) r |= (uint32_t)(BR__CLAMP(v[k], 0.0f, 1.0f) * 255 + 0.5f) << (8 * k);
    return r;
}

static void br__node_fill(br_engine *e, int32_t s, br_nodedesc const *d)
{
    e->pos[s] = d->position;
    br_quat q = d->rotation;
    e->rot[s] = (q.x == 0 && q.y == 0 && q.z == 0 && q.w == 0) ? br__qid() : br__qnorm(q);
    br_v3 sc = d->scale;
    e->scl[s] = (sc.x == 0 && sc.y == 0 && sc.z == 0) ? br__v3(1, 1, 1) : sc;
    br_v4 t = d->tint;
    e->tint[s] = (t.x == 0 && t.y == 0 && t.z == 0 && t.w == 0) ? br__v4(1, 1, 1, 1) : t;
    int32_t m = d->mesh.id ? br__res(e, &e->meshes, d->mesh.id, "node: stale mesh") : 0;
    int32_t mt = d->mat.id ? br__res(e, &e->mats, d->mat.id, "node: stale material") : 0;
    e->mesh[s] = m > 0 ? m : 0;
    e->mat[s] = mt > 0 ? mt : 0;
    e->flags[s] = d->flags;
    e->layers[s] = d->layers ? d->layers : 1;
    e->user[s] = d->user;
    e->drawable_dirty = 1;
    br__touch_node(e, s);
}

br_node br_node_make(br_engine *e, br_nodedesc const *d)
{
    br_node none = {0};
    if (!e) return none;
    br_nodedesc z;
    memset(&z, 0, sizeof z);
    if (!d) d = &z;
    int32_t p = 0;
    if (d->parent.id) {
        p = br__node(e, d->parent);
        if (p < 0) return none;
    }
    int32_t s = br__pool_take(&e->nodes);
    if (s < 0) {
        br__diag(e, BR_D_FULL, "br_node_make: max_nodes reached");
        return none;
    }
    e->child[s] = e->sibling[s] = -1;
    for (int c = 0; c < BR_NCHANNELS; c++) e->motion[s][c] = -1;
    br__link(e, s, p);
    br__node_fill(e, s, d);
    e->topo_dirty = 1;
    br_node h = {br__handle(&e->nodes, s)};
    return h;
}

static void br__motion_end(br_engine *e, int32_t m);

void br_node_drop(br_engine *e, br_node n)
{
    int32_t s = br__node(e, n);
    if (s <= 0) return;
    br__unlink(e, s);
    // the subtree, by an explicit stack (bfs scratch)
    int32_t top = 0;
    e->bfs[top++] = s;
    while (top) {
        int32_t i = e->bfs[--top];
        for (int32_t c = e->child[i]; c >= 0; c = e->sibling[c]) e->bfs[top++] = c;
        for (int c = 0; c < BR_NCHANNELS; c++)
            if (e->motion[i][c] >= 0) br__motion_end(e, e->motion[i][c]);
        e->child[i] = e->sibling[i] = e->parent[i] = -1;
        e->mesh[i] = 0;
        e->flags[i] = BR_HIDDEN;
        br__pool_give(&e->nodes, i);
    }
    e->topo_dirty = 1;
    e->drawable_dirty = 1;
    e->any_dirty = 1;
    e->version++;
}

void br_node_place(br_engine *e, br_node n, br_v3 p, br_quat r, br_v3 sc)
{
    int32_t s = br__node(e, n);
    if (s <= 0) return;
    for (int c = BR_POS; c <= BR_SCALE; c++)
        if (e->motion[s][c] >= 0) br__motion_end(e, e->motion[s][c]);
    e->pos[s] = p;
    e->rot[s] = (r.x == 0 && r.y == 0 && r.z == 0 && r.w == 0) ? br__qid() : br__qnorm(r);
    e->scl[s] = (sc.x == 0 && sc.y == 0 && sc.z == 0) ? br__v3(1, 1, 1) : sc;
    br__touch_node(e, s);
}

void br_node_set(br_engine *e, br_node n, br_nodedesc const *d)
{
    int32_t s = br__node(e, n);
    if (s <= 0 || !d) return;
    br__node_fill(e, s, d);
}

void br_node_set_flags(br_engine *e, br_node n, uint32_t f)
{
    int32_t s = br__node(e, n);
    if (s <= 0 || e->flags[s] == f) return;
    e->flags[s] = f;
    br__touch_node(e, s);
}

void br_node_set_tint(br_engine *e, br_node n, br_v4 t)
{
    int32_t s = br__node(e, n);
    if (s <= 0) return;
    if (e->motion[s][BR_TINT] >= 0) br__motion_end(e, e->motion[s][BR_TINT]);
    e->tint[s] = t;
    br__touch_node(e, s);
}

static br_m4 br__world_m4(br_engine *e, int32_t s)
{
    br_m4 m = br__m4id();
    float const *w = e->world[s];
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) m.m[c * 4 + r] = w[r * 4 + c];
    return m;
}

br_m4 br_node_world(br_engine *e, br_node n)
{
    int32_t s = br__node(e, n);
    return s < 0 ? br__m4id() : br__world_m4(e, s);
}

br_node br_node_child(br_engine *e, br_node n)
{
    br_node r = {0};
    int32_t i = n.id ? br__node(e, n) : 0;
    if (!e || i < 0 || e->child[i] < 0) return r;
    r.id = br__handle(&e->nodes, e->child[i]);
    return r;
}

br_node br_node_next(br_engine *e, br_node n)
{
    br_node r = {0};
    int32_t i = br__node(e, n);
    if (i <= 0 || e->sibling[i] < 0) return r;
    r.id = br__handle(&e->nodes, e->sibling[i]);
    return r;
}

int32_t br_node_bounds(br_engine *e, br_node n, br_v3 *lo, br_v3 *hi)
{
    int32_t s = br__node(e, n);
    if (s < 0) return 0;
    br_v3 l = br__v3(1e30f, 1e30f, 1e30f), h = br__v3(-1e30f, -1e30f, -1e30f);
    int32_t top = 0, any = 0;
    e->bfs[top++] = s;
    while (top) {
        int32_t i = e->bfs[--top];
        for (int32_t c = e->child[i]; c >= 0; c = e->sibling[c]) e->bfs[top++] = c;
        if (e->mesh[i]) {
            l = br__vmin(l, e->wlo[i]);
            h = br__vmax(h, e->whi[i]);
            any = 1;
        }
    }
    if (lo) *lo = l;
    if (hi) *hi = h;
    return any;
}

// Parents before children: breadth first from the world (slot 0).
static void br__order(br_engine *e)
{
    int32_t head = 0, tail = 0;
    e->bfs[tail++] = 0;
    while (head < tail) {
        int32_t i = e->bfs[head++];
        for (int32_t c = e->child[i]; c >= 0; c = e->sibling[c]) e->bfs[tail++] = c;
    }
    e->norder = tail - 1;
    memcpy(e->order, e->bfs + 1, (size_t)e->norder * 4);
    e->topo_dirty = 0;
}

static int32_t br__pipe_of(br_engine *e, int32_t i);

// A node's cached pipeline and whether it casts a shadow.
static void br__node_class(br_engine *e, int32_t i)
{
    int32_t pipe = br__pipe_of(e, i), m = e->mat[i];
    e->pipe[i] = (uint16_t)pipe;
    e->caster[i] = (uint8_t)(!e->hidden[i] && !(e->flags[i] & BR_NO_SHADOW) && !(pipe & 2) && ((pipe >> 7) & 3) != 2 &&
                             !(m && (e->mats.gen[m] & 1) && (e->matv[m].d.flags & BR_MAT_NO_SHADOW)));
}

static void br__dhot_fill(br_engine *e, int32_t k)
{
    int32_t i = (int32_t)e->drawable[k];
    br__dhot *h = &e->dhot[k];
    h->lo = e->wlo[i];
    h->hi = e->whi[i];
    h->slot = (uint32_t)i;
    h->mver = e->mver[i];
    h->layers = e->layers[i];
    h->mesh = (uint16_t)e->mesh[i];
    h->pipe = e->pipe[i];
    h->bits = (uint8_t)((e->hidden[i] ? BR__DH_HIDDEN : 0) | (e->caster[i] ? BR__DH_CASTER : 0) |
                        ((e->flags[i] & BR_OUTLINE_MASK) ? BR__DH_OUTLINE : 0) | (e->meshv[e->mesh[i]].lines ? BR__DH_LINES : 0));
}

static void br__block_bounds(br_engine *e, int32_t b)
{
    br_v3 lo = br__v3(1e30f, 1e30f, 1e30f), hi = br__v3(-1e30f, -1e30f, -1e30f);
    int32_t end = BR__MIN(b * 64 + 64, e->ndrawable);
    for (int32_t k = b * 64; k < end; k++) {
        int32_t i = (int32_t)e->drawable[k];
        lo = br__vmin(lo, e->wlo[i]);
        hi = br__vmax(hi, e->whi[i]);
    }
    e->blo[b] = lo;
    e->bhi[b] = hi;
    e->bdirty[b] = 0;
}

static uint32_t br__part1by2(uint32_t x)
{
    x &= 0x3ff;
    x = (x | (x << 16)) & 0x030000ff;
    x = (x | (x << 8)) & 0x0300f00f;
    x = (x | (x << 4)) & 0x030c30c3;
    x = (x | (x << 2)) & 0x09249249;
    return x;
}

// The nodes that draw, ordered along a Morton curve of their centres, so
// each block of 64 is close together in space and culling can take or
// leave whole blocks.
static void br__drawables(br_engine *e)
{
    int32_t n = 0;
    br_v3 lo = br__v3(1e30f, 1e30f, 1e30f), hi = br__v3(-1e30f, -1e30f, -1e30f);
    for (int32_t k = 0; k < e->norder; k++) {
        int32_t i = e->order[k];
        if (e->mesh[i] && (e->meshes.gen[e->mesh[i]] & 1)) {
            e->drawable[n++] = (uint32_t)i;
            lo = br__vmin(lo, e->wlo[i]);
            hi = br__vmax(hi, e->whi[i]);
        }
    }
    e->ndrawable = n;
    // sort by Morton code (keys in bfs, the order's scratch, two halves)
    uint32_t *key = e->mkey;
    if (n > 64) {
        uint32_t *k2 = (uint32_t *)e->bfs;   // the order's scratch, free here
        br_v3 ext = br__sub(hi, lo);
        float sx = ext.x > 0 ? 1023 / ext.x : 0, sy = ext.y > 0 ? 1023 / ext.y : 0, sz = ext.z > 0 ? 1023 / ext.z : 0;
        for (int32_t k = 0; k < n; k++) {
            int32_t i = (int32_t)e->drawable[k];
            br_v3 c = br__mul(br__add(e->wlo[i], e->whi[i]), 0.5f);
            uint32_t qx = (uint32_t)BR__CLAMP((c.x - lo.x) * sx, 0.0f, 1023.0f), qy = (uint32_t)BR__CLAMP((c.y - lo.y) * sy, 0.0f, 1023.0f);
            uint32_t qz = (uint32_t)BR__CLAMP((c.z - lo.z) * sz, 0.0f, 1023.0f);
            key[k] = br__part1by2(qx) | br__part1by2(qy) << 1 | br__part1by2(qz) << 2;
        }
        // an LSD radix sort of (key, node) by 10-bit digits, through dpos as scratch
        uint32_t *vals = e->drawable, *vtmp = (uint32_t *)e->dpos;
        for (int sh = 0; sh < 30; sh += 10) {
            int32_t cnt[1024];
            memset(cnt, 0, sizeof cnt);
            for (int32_t k = 0; k < n; k++) cnt[(key[k] >> sh) & 1023]++;
            int32_t sum = 0;
            for (int q = 0; q < 1024; q++) { int32_t c = cnt[q]; cnt[q] = sum; sum += c; }
            for (int32_t k = 0; k < n; k++) {
                int32_t d = cnt[(key[k] >> sh) & 1023]++;
                k2[d] = key[k];
                vtmp[d] = vals[k];
            }
            memcpy(key, k2, (size_t)n * 4);
            memcpy(vals, vtmp, (size_t)n * 4);
        }
    }
    for (int32_t k = 0; k < n; k++) {
        int32_t i = (int32_t)e->drawable[k];
        e->dpos[i] = k;
        br__node_class(e, i);
        br__dhot_fill(e, k);
    }
    for (int32_t b = 0; b * 64 < n; b++) br__block_bounds(e, b);
    e->drawable_dirty = 0;
    e->dver++;
}

// World matrices of everything whose own or an ancestor's place changed,
// and the GPU instance records of what changed.
static void br__world_update(br_engine *e)
{
    if (e->topo_dirty) br__order(e);
    if (!e->any_dirty) {
        if (e->drawable_dirty) br__drawables(e);
        return;
    }
    e->nupdates++;
    e->wdirty[0] = 0;
    for (int32_t k = 0; k < e->norder; k++) {
        int32_t i = e->order[k], p = e->parent[i];
        uint8_t wd = e->dirty[i] | e->wdirty[p];
        e->wdirty[i] = wd;
        if (!wd) continue;
        e->dirty[i] = 0;
        e->mver[i] = e->nupdates;
        br_m4 l = br_m4_trs(e->pos[i], e->rot[i], e->scl[i]);
        float const *pw = e->world[p];
        float *w = e->world[i];
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 4; c++)
                w[r * 4 + c] = pw[r * 4] * l.m[c * 4] + pw[r * 4 + 1] * l.m[c * 4 + 1] + pw[r * 4 + 2] * l.m[c * 4 + 2] +
                               (c == 3 ? pw[r * 4 + 3] : 0);
        e->hidden[i] = (uint8_t)((e->flags[i] & BR_HIDDEN) || (p > 0 && e->hidden[p]));
        int32_t ms = e->mesh[i];
        if (ms) {
            br__mesh *m = &e->meshv[ms];
            br_v3 c = br__mul(br__add(m->lo, m->hi), 0.5f), h = br__mul(br__sub(m->hi, m->lo), 0.5f);
            br_v3 wc, wh;
            wc.x = w[0] * c.x + w[1] * c.y + w[2] * c.z + w[3];
            wc.y = w[4] * c.x + w[5] * c.y + w[6] * c.z + w[7];
            wc.z = w[8] * c.x + w[9] * c.y + w[10] * c.z + w[11];
            wh.x = fabsf(w[0]) * h.x + fabsf(w[1]) * h.y + fabsf(w[2]) * h.z;
            wh.y = fabsf(w[4]) * h.x + fabsf(w[5]) * h.y + fabsf(w[6]) * h.z;
            wh.z = fabsf(w[8]) * h.x + fabsf(w[9]) * h.y + fabsf(w[10]) * h.z;
            e->wlo[i] = br__sub(wc, wh);
            e->whi[i] = br__add(wc, wh);
        } else {
            e->wlo[i] = e->whi[i] = br__v3(w[3], w[7], w[11]);
        }
        br__ginst *g = &e->ginst[i];
        memcpy(g->row, w, 48);
        g->mat = (uint32_t)e->mat[i];
        g->flags = e->flags[i];
        g->tint = br__pack_unorm4(e->tint[i]);
        if (i < e->ginst_lo) e->ginst_lo = i;
        if (i > e->ginst_hi) e->ginst_hi = i;
        if (ms && !e->drawable_dirty && e->dpos[i] < e->ndrawable && e->drawable[e->dpos[i]] == (uint32_t)i) {
            br__node_class(e, i);
            br__dhot_fill(e, e->dpos[i]);
            e->bdirty[e->dpos[i] / 64] = 1;
        }
    }
    e->any_dirty = 0;
    e->version++;
    if (e->drawable_dirty) br__drawables(e);
    else
        for (int32_t b = 0; b * 64 < e->ndrawable; b++)
            if (e->bdirty[b]) br__block_bounds(e, b);
}

// ----------------------------------------------------------------------
// Motion
// ----------------------------------------------------------------------

static float br__ease(int32_t k, float s)
{
    s = BR__CLAMP(s, 0.0f, 1.0f);
    switch (k) {
    case BR_EASE_INOUT: return s < 0.5f ? 4 * s * s * s : 1 - (2 - 2 * s) * (2 - 2 * s) * (2 - 2 * s) / 2;
    case BR_EASE_IN: return s * s * s;
    case BR_EASE_OUT: return 1 - (1 - s) * (1 - s) * (1 - s);
    case BR_EASE_BACK: {
        float c1 = 1.70158f, c3 = c1 + 1, u = s - 1;
        return 1 + c3 * u * u * u + c1 * u * u;
    }
    default: return s;
    }
}

// x moving at rate, kept inside [lo, hi], easing over soft into a limit.
static float br__limit(float x, float rate, float lo, float hi, float soft)
{
    if (lo > hi) { float t = lo; lo = hi; hi = t; }
    float d = BR__MIN(soft, (hi - lo) / 2);
    if (d > 0 && rate > 0 && x > hi - d) return hi - d * expf(-(x - (hi - d)) / d);
    if (d > 0 && rate < 0 && x < lo + d) return lo + d * expf((x - (lo + d)) / d);
    return BR__CLAMP(x, lo, hi);
}

static br_v4 br__chan_get(br_engine *e, int32_t s, int32_t ch)
{
    switch (ch) {
    case BR_POS: return br__v4(e->pos[s].x, e->pos[s].y, e->pos[s].z, 0);
    case BR_ROT: return e->rot[s];
    case BR_SCALE: return br__v4(e->scl[s].x, e->scl[s].y, e->scl[s].z, 0);
    default: return e->tint[s];
    }
}

static b32 br__chan_set(br_engine *e, int32_t s, int32_t ch, br_v4 v)
{
    br_v4 o = br__chan_get(e, s, ch);
    if (!memcmp(&o, &v, sizeof v)) return 0;
    switch (ch) {
    case BR_POS: e->pos[s] = br__v3(v.x, v.y, v.z); break;
    case BR_ROT: e->rot[s] = v; break;
    case BR_SCALE: e->scl[s] = br__v3(v.x, v.y, v.z); break;
    default: e->tint[s] = v; break;
    }
    e->dirty[s] = 1;
    return 1;
}

// A path's value at local time tau (seconds into it).
static br_v4 br__path(br_engine *e, br__motion *mo, double tau, b32 rot)
{
    int32_t n = mo->m.nkeys;
    float const *tm = e->keys + mo->keys;
    float const *val = tm + n;
    int32_t stride = mo->m.interp == 2 ? 12 : 4, off = mo->m.interp == 2 ? 4 : 0;
    float len = tm[n - 1];
    if (mo->m.loop && len > 0) {
        tau = fmod(tau, (double)len);
        if (tau < 0) tau += len;
    }
    float t = (float)tau;
    if (t <= tm[0] || n == 1) {
        float const *v = val + off;
        return br__v4(v[0], v[1], v[2], v[3]);
    }
    if (t >= tm[n - 1]) {
        float const *v = val + (iz)(n - 1) * stride + off;
        return br__v4(v[0], v[1], v[2], v[3]);
    }
    int32_t lo = 0, hi = n - 1;   // tm[lo] <= t < tm[hi]
    while (hi - lo > 1) {
        int32_t mid = (lo + hi) / 2;
        if (tm[mid] <= t) lo = mid;
        else hi = mid;
    }
    float dt = tm[hi] - tm[lo], s = dt > 0 ? (t - tm[lo]) / dt : 0;
    float const *a = val + (iz)lo * stride + off, *b = val + (iz)hi * stride + off;
    br_v4 va = br__v4(a[0], a[1], a[2], a[3]), vb = br__v4(b[0], b[1], b[2], b[3]);
    if (mo->m.interp == 1) return va;
    if (mo->m.interp == 2) {
        float s2 = s * s, s3 = s2 * s;
        br_v4 ao = br__v4(a[4], a[5], a[6], a[7]), bi = br__v4(b[-4], b[-3], b[-2], b[-1]);
        br_v4 r = br__v4add(br__v4add(br__v4mul(va, 2 * s3 - 3 * s2 + 1), br__v4mul(ao, (s3 - 2 * s2 + s) * dt)),
                            br__v4add(br__v4mul(vb, -2 * s3 + 3 * s2), br__v4mul(bi, (s3 - s2) * dt)));
        return rot ? br__qnorm(r) : r;
    }
    return rot ? br__slerp(va, vb, s) : br__v4lerp(va, vb, s);
}

// The motion's own value at t (without the blend from the one it replaced).
static br_v4 br__mo_base(br_engine *e, br__motion *mo, double t)
{
    br_motion const *m = &mo->m;
    b32 rot = mo->ch == BR_ROT;
    double dt = t - m->start;
    switch (m->kind) {
    case BR_TWEEN: {
        float s = m->duration > 0 ? (float)(dt / m->duration) : 1.0f;
        s = br__ease(m->ease, s);
        if (dt < 0) s = br__ease(m->ease, 0);
        return rot ? br__slerp(mo->from, m->to, s) : br__v4lerp(mo->from, m->to, s);
    }
    case BR_RATE: {
        if (dt < 0) dt = 0;
        if (rot) {
            br_v3 ax = br__v3(m->rate.x, m->rate.y, m->rate.z);
            float w = br__len(ax);
            float ang = (float)(w * dt);
            if (m->limited) ang = br__limit(ang, w, m->lo.x, m->hi.x, m->soft);
            return br_qmul(br_axis_angle(ax, ang), mo->from);
        }
        float r[4] = {m->rate.x, m->rate.y, m->rate.z, m->rate.w};
        float f[4] = {mo->from.x, mo->from.y, mo->from.z, mo->from.w};
        float l[4] = {m->lo.x, m->lo.y, m->lo.z, m->lo.w}, h[4] = {m->hi.x, m->hi.y, m->hi.z, m->hi.w};
        float o[4];
        for (int k = 0; k < 4; k++) {
            o[k] = f[k] + (float)(r[k] * dt);
            if (m->limited) o[k] = br__limit(o[k], r[k], l[k], h[k], m->soft);
        }
        return br__v4(o[0], o[1], o[2], o[3]);
    }
    case BR_WAVE: {
        float ph = m->period > 0 && dt > 0 ? sinf((float)(2 * 3.14159265358979 * fmod(dt / m->period, 1.0))) : 0;
        if (rot) {
            br_v3 ax = br__v3(m->amp.x, m->amp.y, m->amp.z);
            return br_qmul(br_axis_angle(ax, br__len(ax) * ph), mo->from);
        }
        return br__v4add(mo->from, br__v4mul(m->amp, ph));
    }
    case BR_PATH: {
        float sp = m->speed != 0 ? m->speed : 1;
        return br__path(e, mo, dt < 0 ? 0 : dt * sp, rot);
    }
    default: return m->to;
    }
}

// The value shown at t: the motion's own, plus what is left of the blend.
static br_v4 br__mo_value(br_engine *e, br__motion *mo, double t)
{
    br_v4 v = br__mo_base(e, mo, t);
    if (mo->bw > 0) {
        float tau = (float)(t - mo->bt0);
        if (tau < 0) tau = 0;
        float k = expf(-mo->bw * tau);
        if (mo->ch == BR_ROT) {
            // off and offv are rotation vectors: the same critically damped
            // decay as positions, so orientation and angular speed are kept
            br_v3 o = br__v3(mo->off.x, mo->off.y, mo->off.z), ov = br__v3(mo->offv.x, mo->offv.y, mo->offv.z);
            br_v3 r = br__mul(br__add(o, br__mul(br__add(ov, br__mul(o, mo->bw)), tau)), k);
            v = br__qnorm(br_qmul(br__qexp(r), v));
        } else {
            v = br__v4add(v, br__v4mul(br__v4add(mo->off, br__v4mul(br__v4add(mo->offv, br__v4mul(mo->off, mo->bw)), tau)), k));
        }
    }
    return v;
}

// When the motion stops changing (its own and its blend); +inf: never.
static double br__mo_until(br__motion *mo)
{
    br_motion const *m = &mo->m;
    double end = m->start;
    switch (m->kind) {
    case BR_TWEEN: end = m->start + BR__MAX(m->duration, 0.0f); break;
    case BR_RATE: {
        if (!m->limited) {
            b32 moving = m->rate.x != 0 || m->rate.y != 0 || m->rate.z != 0 || (mo->ch == BR_TINT && m->rate.w != 0);
            end = moving ? BR__INF : m->start;
            break;
        }
        float r[4] = {m->rate.x, m->rate.y, m->rate.z, mo->ch == BR_TINT ? m->rate.w : 0};
        float f[4] = {mo->from.x, mo->from.y, mo->from.z, mo->from.w};
        float l[4] = {m->lo.x, m->lo.y, m->lo.z, m->lo.w}, h[4] = {m->hi.x, m->hi.y, m->hi.z, m->hi.w};
        int nk = 4;
        if (mo->ch == BR_ROT) {
            r[0] = sqrtf(m->rate.x * m->rate.x + m->rate.y * m->rate.y + m->rate.z * m->rate.z);
            f[0] = 0;
            nk = 1;
        }
        double t = m->start;
        for (int k = 0; k < nk; k++) {
            if (r[k] == 0) continue;
            float lo = BR__MIN(l[k], h[k]), hi = BR__MAX(l[k], h[k]);
            float goal = r[k] > 0 ? hi : lo, d = BR__MIN(m->soft, (hi - lo) / 2);
            double need = (goal - f[k]) / r[k];
            if (d > 0) need += 9.3 * d / fabsf(r[k]);   // within 1e-4 of the limit
            if (need > 0) t = BR__MAX(t, m->start + need);
        }
        end = t;
        break;
    }
    case BR_WAVE: end = m->period > 0 ? BR__INF : m->start; break;
    case BR_PATH: {
        if (m->loop || m->nkeys <= 0) { end = m->nkeys > 1 ? BR__INF : m->start; break; }
        float sp = m->speed != 0 ? fabsf(m->speed) : 1;
        end = m->start + mo->m.times[m->nkeys - 1] / sp;
        break;
    }
    default: break;
    }
    if (mo->bw > 0) end = BR__MAX(end, mo->bt0 + 14.0 / mo->bw);
    return end;
}

static void br__motion_end(br_engine *e, int32_t m)
{
    br__motion *mo = &e->mo[m];
    if (mo->node > 0 && e->motion[mo->node][mo->ch] == m) e->motion[mo->node][mo->ch] = -1;
    if (mo->owned) br__ranges_give(&e->kranges, mo->keys, mo->owned);
    mo->owned = 0;
    mo->node = 0;
    for (int32_t k = 0; k < e->nactive; k++)
        if (e->active[k] == m) { e->active[k] = e->active[--e->nactive]; break; }
    e->mofree[e->nmofree++] = m;
}

static int32_t br__keys_take(br_engine *e, int32_t n)
{
    return n <= 0 ? -1 : br__ranges_take(&e->kranges, n);
}

static int32_t br__motion_start(br_engine *e, int32_t s, int32_t ch, br_motion const *m, int32_t keys)
{
    br_v4 old = br__chan_get(e, s, ch), oldv = br__v4(0, 0, 0, 0);
    int32_t prev = e->motion[s][ch];
    double t = e->now;
    if (prev >= 0) {
        br__motion *pm = &e->mo[prev];
        old = br__mo_value(e, pm, t);
        if (ch != BR_ROT) oldv = br__v4mul(br__v4sub(old, br__mo_value(e, pm, t - 1e-3)), 1e3f);
        else {   // angular velocity, as a rotation vector a second
            br_v3 w = br__mul(br__qlog(br_qmul(old, br__qconj(br__mo_value(e, pm, t - 1e-3)))), 1e3f);
            oldv = br__v4(w.x, w.y, w.z, 0);
        }
        br__motion_end(e, prev);
    }
    int32_t mi;
    if (e->nmofree) mi = e->mofree[--e->nmofree];
    else if (e->mohi < e->d.max_motions) mi = e->mohi++;
    else {
        br__diag(e, BR_D_FULL, "br_move: max_motions reached");
        return -1;
    }
    br__motion *mo = &e->mo[mi];
    memset(mo, 0, sizeof *mo);
    mo->node = s;
    mo->ch = ch;
    mo->m = *m;
    mo->keys = keys;
    if (ch == BR_ROT) {
        mo->m.to = br__qnorm(m->to);
        b32 nofrom = m->from.x == 0 && m->from.y == 0 && m->from.z == 0 && m->from.w == 0;
        mo->from = (m->kind == BR_TWEEN || nofrom) ? old : br__qnorm(m->from);
    } else {
        mo->from = m->kind == BR_TWEEN ? old : m->from;
    }
    if (m->kind == BR_PATH && keys >= 0) mo->m.times = e->keys + keys;
    if (m->blend > 0) {
        br_v4 nv = br__mo_base(e, mo, t);
        if (ch == BR_ROT) {
            br_v3 o = br__qlog(br_qmul(old, br__qconj(nv)));
            br_quat nvn = br__mo_base(e, mo, t + 1e-3);
            br_v3 wn = br__mul(br__qlog(br_qmul(nvn, br__qconj(nv))), 1e3f);
            mo->off = br__v4(o.x, o.y, o.z, 0);
            mo->offv = br__v4(oldv.x - wn.x, oldv.y - wn.y, oldv.z - wn.z, 0);
        } else {
            // the new motion's speed from just after now: it may start now
            br_v4 nvn = br__mo_base(e, mo, t + 1e-3);
            mo->off = br__v4sub(old, nv);
            mo->offv = br__v4sub(oldv, br__v4mul(br__v4sub(nvn, nv), 1e3f));
        }
        mo->bt0 = t;
        mo->bw = 6.64f / m->blend;
    }
    e->motion[s][ch] = mi;
    e->active[e->nactive++] = mi;
    e->wake = t;
    return mi;
}

void br_move(br_engine *e, br_node n, int32_t ch, br_motion const *m)
{
    int32_t s = br__node(e, n);
    if (s <= 0 || !m) return;
    if (ch < 0 || ch >= BR_NCHANNELS || m->kind < BR_HOLD || m->kind > BR_PATH) {
        br__diag(e, BR_D_ARG, "br_move: bad channel or kind");
        return;
    }
    int32_t keys = -1;
    if (m->kind == BR_PATH) {
        int32_t per = m->interp == 2 ? 12 : 4;
        if (m->nkeys <= 0 || !m->times || !m->values || m->nkeys > (1 << 24)) {
            br__diag(e, BR_D_ARG, "br_move: a path needs keys");
            return;
        }
        for (int32_t i = 1; i < m->nkeys; i++) {
            if (!(m->times[i] >= m->times[i - 1])) {
                br__diag(e, BR_D_ARG, "br_move: path times must not decrease");
                return;
            }
        }
        keys = br__keys_take(e, m->nkeys * (1 + per));
        if (keys < 0) {
            br__diag(e, BR_D_FULL, "br_move: max_keys reached");
            return;
        }
        memcpy(e->keys + keys, m->times, (size_t)m->nkeys * 4);
        memcpy(e->keys + keys + m->nkeys, m->values, (size_t)m->nkeys * (size_t)per * 4);
    }
    int32_t mi = br__motion_start(e, s, ch, m, keys);
    if (keys >= 0) {
        if (mi >= 0) e->mo[mi].owned = m->nkeys * (1 + (m->interp == 2 ? 12 : 4));
        else br__ranges_give(&e->kranges, keys, m->nkeys * (1 + (m->interp == 2 ? 12 : 4)));
    }
}

void br_stop(br_engine *e, br_node n, int32_t ch)
{
    int32_t s = br__node(e, n);
    if (s <= 0 || ch < 0 || ch >= BR_NCHANNELS || e->motion[s][ch] < 0) return;
    br__motion *mo = &e->mo[e->motion[s][ch]];
    if (br__chan_set(e, s, ch, br__mo_value(e, mo, e->now))) e->any_dirty = 1;
    br__motion_end(e, e->motion[s][ch]);
}

br_v4 br_shown(br_engine *e, br_node n, int32_t ch)
{
    int32_t s = br__node(e, n);
    if (s < 0 || ch < 0 || ch >= BR_NCHANNELS) return br__v4(0, 0, 0, 0);
    return br__chan_get(e, s, ch);
}

int32_t br_moving(br_engine *e, br_node n, int32_t ch)
{
    int32_t s = br__node(e, n);
    if (s < 0 || ch < 0 || ch >= BR_NCHANNELS || e->motion[s][ch] < 0) return 0;
    br__motion *mo = &e->mo[e->motion[s][ch]];
    return e->now >= mo->m.start && e->now < br__mo_until(mo);
}

// Animations play by starting a path motion per channel; the keys stay in
// the pool where the loader put them.
void br_anim_play(br_engine *e, br_anim a, double start, float speed, int32_t loop)
{
    int32_t s = br__res(e, &e->anims, a.id, "br_anim_play: stale animation");
    if (s < 0) return;
    br__anim *an = &e->animv[s];
    for (int32_t i = 0; i < an->nch; i++) {
        br__achan *c = &an->ch[i];
        if (c->node <= 0 || !(e->nodes.gen[c->node] & 1)) continue;
        br_motion m;
        memset(&m, 0, sizeof m);
        m.kind = BR_PATH;
        m.start = start;
        m.nkeys = c->nkeys;
        m.interp = c->interp;
        m.loop = loop;
        m.speed = speed;
        m.times = e->keys + c->keys;
        m.values = e->keys + c->keys + c->nkeys;
        br__motion_start(e, c->node, c->ch, &m, c->keys);
    }
}

void br_anim_stop(br_engine *e, br_anim a)
{
    int32_t s = br__res(e, &e->anims, a.id, "br_anim_stop: stale animation");
    if (s < 0) return;
    br__anim *an = &e->animv[s];
    for (int32_t i = 0; i < an->nch; i++) {
        int32_t nd = an->ch[i].node;
        if (nd > 0 && (e->nodes.gen[nd] & 1) && e->motion[nd][an->ch[i].ch] >= 0) {
            br_node h = {br__handle(&e->nodes, nd)};
            br_stop(e, h, an->ch[i].ch);
        }
    }
}

void br_anim_drop(br_engine *e, br_anim a)
{
    int32_t s = br__res(e, &e->anims, a.id, "br_anim_drop: stale animation");
    if (s < 0) return;
    br_anim_stop(e, a);
    br__anim *an = &e->animv[s];
    for (int32_t i = 0; i < an->nch; i++) {
        br__achan *c = &an->ch[i];
        br__ranges_give(&e->kranges, c->keys, c->nkeys * (1 + (c->interp == 2 ? 12 : 4)));
    }
    br__heap_free(&e->heap, an->ch, (iz)(an->cap + 1) * (iz)sizeof(br__achan));
    memset(an, 0, sizeof *an);
    br__pool_give(&e->anims, s);
}

float br_anim_length(br_engine *e, br_anim a)
{
    int32_t s = br__res(e, &e->anims, a.id, "br_anim_length: stale animation");
    return s < 0 ? 0 : e->animv[s].length;
}

// Motion evaluation in parallel chunks: each motion writes only its own
// node's channel, and no two motions share one.
typedef struct { br_engine *e; double t; uint8_t *changed; int32_t chunk; } br__mojob;

static void br__mo_chunk(void *arg, int32_t c, int32_t w)
{
    (void)w;
    br__mojob *j = (br__mojob *)arg;
    br_engine *e = j->e;
    int32_t a = c * j->chunk, b = BR__MIN(a + j->chunk, e->nactive);
    for (int32_t k = a; k < b; k++) {
        br__motion *mo = &e->mo[e->active[k]];
        j->changed[k] = (uint8_t)br__chan_set(e, mo->node, mo->ch, br__mo_value(e, mo, j->t));
    }
}

void br_update(br_engine *e, double now)
{
    if (!e) return;
    double t0 = br__ms(e);
    e->now = now;
    e->started = 1;
    double wake = BR__INF;
    if (e->nactive) {
        br_mark mk = br_save(e->arena);
        uint8_t *changed = BR__NEW(e->arena, uint8_t, e->nactive);
        if (changed) {
            br__mojob j;
            j.e = e;
            j.t = now;
            j.changed = changed;
            j.chunk = 1024;
            int32_t nch = (e->nactive + j.chunk - 1) / j.chunk;
            if (e->host.workers && e->host.workers->run && nch > 1) e->host.workers->run(e->host.workers->ctx, nch, br__mo_chunk, &j);
            else for (int32_t c = 0; c < nch; c++) br__mo_chunk(&j, c, 0);
            for (int32_t k = 0; k < e->nactive; k++)
                if (changed[k]) { e->any_dirty = 1; break; }
        }
        br_reset(e->arena, mk);
        // finished motions leave their last value in place
        for (int32_t k = 0; k < e->nactive;) {
            int32_t m = e->active[k];
            br__motion *mo = &e->mo[m];
            double until = br__mo_until(mo);
            if (now >= until) {
                br__chan_set(e, mo->node, mo->ch, br__mo_value(e, mo, until));
                e->any_dirty = 1;
                br__motion_end(e, m);   // swaps the last into k
                continue;
            }
            double w = now < mo->m.start && !(mo->bw > 0) ? mo->m.start : now;
            if (w < wake) wake = w;
            k++;
        }
    }
    e->wake = wake;
    // material code that calls br_time() changes the picture as time goes
    if (br__timed(e) && now != e->timed_now) {
        e->timed_now = now;
        e->version++;
        e->timed_version = e->version;
    }
    br__world_update(e);
    e->update_ms = br__ms(e) - t0;
}

double br_wake(br_engine *e)
{
    if (!e) return BR__INF;
    double w = e->wake;
    for (int32_t i = 1; i <= e->views.hi; i++) {
        if (!(e->views.gen[i] & 1)) continue;
        br__view *v = e->viewv[i];
        if (!v->ever || v->drawn_version != e->version || v->glide > 0 || v->path) return e->now;
        if (memcmp(&v->drawn_cam, &v->cam, sizeof v->cam)) return e->now;
        int32_t rf = v->d.refine_frames > 0 ? v->d.refine_frames : 16;
        if ((v->d.features & BR_REFINE) && v->refine < rf) return e->now;
    }
    if (e->any_dirty || e->topo_dirty || br__timed(e)) return e->now;
    return w;
}

void br_touch(br_engine *e)
{
    if (e) e->version++;
}

// ----------------------------------------------------------------------
// Lights and environment
// ----------------------------------------------------------------------

br_light br_light_make(br_engine *e, br_lightdesc const *d)
{
    br_light none = {0};
    if (!e || !d) return none;
    int32_t s = br__pool_take(&e->lights);
    if (s < 0) {
        br__diag(e, BR_D_FULL, "br_light_make: max_lights reached");
        return none;
    }
    e->lightv[s].d = *d;
    e->version++;
    br_light h = {br__handle(&e->lights, s)};
    return h;
}

void br_light_set(br_engine *e, br_light l, br_lightdesc const *d)
{
    int32_t s = br__res(e, &e->lights, l.id, "br_light_set: stale light");
    if (s < 0 || !d) return;
    e->lightv[s].d = *d;
    e->version++;
}

br_lightdesc br_light_get(br_engine *e, br_light l)
{
    br_lightdesc z;
    memset(&z, 0, sizeof z);
    int32_t s = br__res(e, &e->lights, l.id, "br_light_get: stale light");
    return s < 0 ? z : e->lightv[s].d;
}

void br_light_drop(br_engine *e, br_light l)
{
    int32_t s = br__res(e, &e->lights, l.id, "br_light_drop: stale light");
    if (s < 0) return;
    br__pool_give(&e->lights, s);
    e->version++;
}

// The procedural sky's radiance toward d (unit), without the sun's disk;
// the same function is in the shaders (br_sky_radiance).
static br_v3 br__sky(br_engine *e, br_v3 d)
{
    float y = d.y;
    br_v3 c;
    if (y >= 0) {
        float t = sqrtf(BR__MIN(y, 1.0f));
        c = br__add(br__mul(e->sky_hor, 1 - t), br__mul(e->sky_zen, t));
    } else {
        float t = 1 - expf(y * 5);
        c = br__add(br__mul(e->sky_hor, 1 - t), br__mul(e->sky_gnd, t));
    }
    return c;
}

static void br__sh_add(float sh[9][3], br_v3 d, br_v3 c, float w)
{
    float b[9] = {0.282095f, 0.488603f * d.y, 0.488603f * d.z, 0.488603f * d.x, 1.092548f * d.x * d.y,
                  1.092548f * d.y * d.z, 0.315392f * (3 * d.z * d.z - 1), 1.092548f * d.x * d.z,
                  0.546274f * (d.x * d.x - d.y * d.y)};
    for (int i = 0; i < 9; i++) {
        sh[i][0] += b[i] * c.x * w;
        sh[i][1] += b[i] * c.y * w;
        sh[i][2] += b[i] * c.z * w;
    }
}

void br_env_set(br_engine *e, br_envdesc const *din)
{
    if (!e || !din) return;
    br_envdesc d = *din;
    if (d.intensity <= 0) d.intensity = 1;
    br_v3 z = br__v3(0, 0, 0);
    b32 noz = !memcmp(&d.zenith, &z, sizeof z), noh = !memcmp(&d.horizon, &z, sizeof z), nog = !memcmp(&d.ground, &z, sizeof z);
    if (d.kind == BR_ENV_SKY && noz && noh && nog) {
        // A clear day, linear. On a horizontal surface this sky gives 27
        // percent of the light br_sun's sun gives from 63 degrees up (a
        // clear sky gives roughly 15 to 30), blue over red 2.3. Before 1.4
        // it gave 44 percent at 2.6: pale blue shadows, a flat picture.
        // The ground is a neutral grey that fades into the horizon's haze.
        d.zenith = br__v3(0.08f, 0.145f, 0.30f);
        d.horizon = br__v3(0.49f, 0.56f, 0.66f);
        d.ground = br__v3(0.24f, 0.23f, 0.22f);
    }
    if (d.kind == BR_ENV_COLOR) d.horizon = d.ground = d.zenith;
    if (d.kind == BR_ENV_IMAGE && (!d.pixels || d.width <= 1 || d.height <= 1 || d.width > 16384 || d.height > 8192)) {
        br__diag(e, BR_D_ARG, "br_env: an image environment needs pixels");
        d.kind = BR_ENV_SKY;
        d.pixels = 0;
    }
    e->env = d;
    e->sky_zen = br__mul(d.zenith, d.intensity);
    e->sky_hor = br__mul(d.horizon, d.intensity);
    e->sky_gnd = br__mul(d.ground, d.intensity);
    // irradiance as SH9, convolved with the cosine lobe and divided by pi:
    // the shader's sum is the diffuse light for an albedo of 1
    float sh[9][3];
    memset(sh, 0, sizeof sh);
    int32_t W = 128, H = 64;
    float cr = cosf(d.rotation), sr = sinf(d.rotation);
    float wsum = 0;
    for (int32_t j = 0; j < H; j++) {
        float th = BR__PI * ((float)j + 0.5f) / (float)H;
        for (int32_t i = 0; i < W; i++) {
            float ph = 2 * BR__PI * ((float)i + 0.5f) / (float)W;
            br_v3 dir = br__v3(sinf(th) * sinf(ph), cosf(th), sinf(th) * cosf(ph));
            float w = sinf(th) * (BR__PI / (float)H) * (2 * BR__PI / (float)W);
            br_v3 c;
            if (d.kind == BR_ENV_IMAGE) {
                // equirect: u = 0.5 + atan2(x, -z) / 2pi, v = acos(y) / pi
                br_v3 r = br__v3(cr * dir.x + sr * dir.z, dir.y, -sr * dir.x + cr * dir.z);
                float u = 0.5f + atan2f(r.x, -r.z) / (2 * BR__PI), v = acosf(BR__CLAMP(r.y, -1.0f, 1.0f)) / BR__PI;
                int32_t px = BR__CLAMP((int32_t)(u * (float)d.width), 0, d.width - 1);
                int32_t py = BR__CLAMP((int32_t)(v * (float)d.height), 0, d.height - 1);
                float const *p = d.pixels + ((iz)py * d.width + px) * 3;
                c = br__mul(br__v3(p[0], p[1], p[2]), d.intensity);
            } else {
                c = br__sky(e, dir);
            }
            br__sh_add(sh, dir, c, w);
            wsum += w;
        }
    }
    float A[9] = {BR__PI, 2 * BR__PI / 3, 2 * BR__PI / 3, 2 * BR__PI / 3, BR__PI / 4, BR__PI / 4, BR__PI / 4, BR__PI / 4, BR__PI / 4};
    float norm = 4 * BR__PI / wsum;
    for (int i = 0; i < 9; i++)
        for (int k = 0; k < 3; k++) e->sh[i][k] = sh[i][k] * norm * A[i] / BR__PI;
    e->env_dirty = 1;
    e->version++;
    if (e->restorable) {   // the picture, kept for br_gpu_restore
        br__heap_free(&e->heap, e->keep_env, e->keep_env_n * 4);
        e->keep_env = 0;
        e->keep_env_n = 0;
        if (d.kind == BR_ENV_IMAGE) {
            iz n = (iz)d.width * d.height * 3;
            e->keep_env = (float *)br__heap_alloc(e->arena, &e->heap, n * 4);
            if (e->keep_env) {
                memcpy(e->keep_env, d.pixels, (size_t)n * 4);
                e->keep_env_n = n;
            }
        }
    }
    // with a GPU, the picture is uploaded now (the caller may free its
    // pixels when this returns); the cubes are baked now if the bake's
    // program is built, else at the next draw (br_view_warm begins it:
    // a first picture does not wait for it here)
    if (e->gl && br__gl_here(e, "br_env_set")) br__gl_env_set(e);
    e->env.pixels = 0;
}

// ----------------------------------------------------------------------
// Views and cameras
// ----------------------------------------------------------------------

static br__view *br__viewp(br_engine *e, br_view v)
{
    int32_t s = br__res(e, &e->views, v.id, "stale view");
    return s < 0 ? 0 : e->viewv[s];
}

static br_camera br__cam_fill(br_camera c)
{
    if (c.fov <= 0) c.fov = 1.0471976f;
    if (c.near <= 0) c.near = 0.05f;
    if (c.up.x == 0 && c.up.y == 0 && c.up.z == 0) c.up = br__v3(0, 1, 0);
    br_v3 dv = br__sub(c.target, c.position);
    if (br__dot(dv, dv) < 1e-12f) c.target = br__add(c.position, br__v3(0, 0, -1));
    return c;
}

br_view br_view_make(br_engine *e, br_viewdesc const *d)
{
    br_view none = {0};
    if (!e || !d) return none;
    int32_t s = br__pool_take(&e->views);
    if (s < 0) {
        br__diag(e, BR_D_FULL, "br_view_make: max_views reached");
        return none;
    }
    br__view *v = e->viewv[s];
    if (!v) v = e->viewv[s] = BR__NEW(e->arena, br__view, 1);
    if (!v) {
        br__pool_give(&e->views, s);
        br__diag(e, BR_D_OOM, "br_view_make: no room");
        return none;
    }
    struct br__vgl *g = v->g;   // GPU side kept from a dropped view: reused
    memset(v, 0, sizeof *v);
    v->g = g;
    v->d = *d;
    br_camera c;
    memset(&c, 0, sizeof c);
    c.position = br__v3(0, 2, 6);
    v->cam = br__cam_fill(c);
    br_view h = {br__handle(&e->views, s)};
    return h;
}

void br_view_set(br_engine *e, br_view vh, br_viewdesc const *d)
{
    br__view *v = br__viewp(e, vh);
    if (!v || !d) return;
    v->d = *d;
    v->ever = 0;
    v->refine = 0;
}

static void br__path_free(br_engine *e, br__view *v);

void br_view_drop(br_engine *e, br_view vh)
{
    int32_t s = br__res(e, &e->views, vh.id, "br_view_drop: stale view");
    if (s < 0) return;
    br__gl_view_free(e, e->viewv[s]);
    br__path_free(e, e->viewv[s]);
    br__pool_give(&e->views, s);
}

static void br__path_free(br_engine *e, br__view *v)
{
    if (!v->path) return;
    br__heap_free(&e->heap, v->path, (iz)v->path_n * (iz)sizeof(br_camera));
    br__heap_free(&e->heap, v->path_t, (iz)v->path_n * 4);
    v->path = 0;
    v->path_t = 0;
    v->path_n = 0;
}

void br_view_camera_path(br_engine *e, br_view vh, br_camera const *keys, float const *times, int32_t n, double start, int32_t loop)
{
    br__view *v = br__viewp(e, vh);
    if (!v) return;
    if (!keys || !times || n < 2 || n > 4096) {
        br__diag(e, BR_D_ARG, "br_view_camera_path: needs 2 to 4096 keys and their times");
        return;
    }
    for (int32_t i = 1; i < n; i++)
        if (!(times[i] > times[i - 1])) {
            br__diag(e, BR_D_ARG, "br_view_camera_path: times must increase");
            return;
        }
    br__path_free(e, v);
    v->path = (br_camera *)br__heap_alloc(e->arena, &e->heap, (iz)n * (iz)sizeof(br_camera));
    v->path_t = (float *)br__heap_alloc(e->arena, &e->heap, (iz)n * 4);
    if (!v->path || !v->path_t) {
        br__diag(e, BR_D_OOM, "br_view_camera_path: no room for the keys");
        v->path = 0;
        v->path_t = 0;
        return;
    }
    for (int32_t i = 0; i < n; i++) v->path[i] = br__cam_fill(keys[i]);
    memcpy(v->path_t, times, (size_t)n * 4);
    v->path_n = n;
    v->path_loop = loop != 0;
    v->path_t0 = start;
    v->glide = 0;
}

void br_view_set_camera(br_engine *e, br_view vh, br_camera const *c, float glide)
{
    br__view *v = br__viewp(e, vh);
    if (!v || !c) return;
    br__path_free(e, v);
    br_camera n = br__cam_fill(*c);
    if (glide > 0 && v->ever) {
        v->cam_from = v->cam;
        v->cam_to = n;
        v->glide_t0 = e->now;
        v->glide = glide;
    } else {
        v->cam = n;
        v->glide = 0;
    }
}

br_camera br_view_get_camera(br_engine *e, br_view vh)
{
    br__view *v = br__viewp(e, vh);
    br_camera z;
    memset(&z, 0, sizeof z);
    return v ? v->cam : z;
}

uint32_t br_view_texture(br_engine *e, br_view vh)
{
    br__view *v = br__viewp(e, vh);
    return v ? br__gl_view_texture(v) : 0;
}

int32_t br_view_read(br_engine *e, br_view vh, uint8_t *rgba)
{
    br__view *v = br__viewp(e, vh);
    if (!v || !rgba || !e->gl || !br__gl_here(e, "br_view_read")) return 0;
    return br__gl_read(e, v, rgba);
}

int32_t br_view_read_begin(br_engine *e, br_view vh)
{
    br__view *v = br__viewp(e, vh);
    if (!v || !e->gl || !br__gl_here(e, "br_view_read_begin")) return 0;
    return br__gl_read_begin(e, v);
}

int32_t br_view_read_end(br_engine *e, br_view vh, uint8_t *rgba)
{
    br__view *v = br__viewp(e, vh);
    if (!v || !rgba || !e->gl || !br__gl_here(e, "br_view_read_end")) return 0;
    return br__gl_read_end(e, v, rgba);
}

br_stats br_view_stats(br_engine *e, br_view vh)
{
    br__view *v = br__viewp(e, vh);
    br_stats z;
    memset(&z, 0, sizeof z);
    if (!v) return z;
    v->st.cpu_update_ms = e->update_ms;
    return v->st;
}

void br_view_hook(br_engine *e, br_view vh, int32_t hook, br_hookfn fn, void *ctx)
{
    br__view *v = br__viewp(e, vh);
    if (!v || hook < 0 || hook >= BR_NHOOKS) return;
    v->hook[hook] = fn;
    v->hookctx[hook] = ctx;
    v->ever = 0;
}

// The camera between two: the target moves straight, the eye swings round
// it (direction slerped, distance interpolated geometrically), so a glide
// never cuts through what is looked at.
static br_camera br__cam_mix(br_camera a, br_camera b, float s)
{
    br_camera c = b;
    c.target = br__add(a.target, br__mul(br__sub(b.target, a.target), s));
    br_v3 oa = br__sub(a.position, a.target), ob = br__sub(b.position, b.target);
    float la = br__len(oa), lb = br__len(ob);
    br_v3 da = br__mul(oa, la > 0 ? 1 / la : 0), db = br__mul(ob, lb > 0 ? 1 / lb : 0);
    float dt = BR__CLAMP(br__dot(da, db), -1.0f, 1.0f), th = acosf(dt);
    br_v3 d;
    if (th < 1e-3f || th > 3.1f) d = br__norm(br__add(br__mul(da, 1 - s), br__mul(db, s)));
    else d = br__add(br__mul(da, sinf((1 - s) * th) / sinf(th)), br__mul(db, sinf(s * th) / sinf(th)));
    float l = (la > 0 && lb > 0) ? la * powf(lb / la, s) : la + (lb - la) * s;
    c.position = br__add(c.target, br__mul(d, l));
    c.fov = a.fov + (b.fov - a.fov) * s;
    c.ortho = a.ortho + (b.ortho - a.ortho) * s;
    return c;
}

static br_v3 br__catmull(br_v3 p0, br_v3 p1, br_v3 p2, br_v3 p3, float t)
{
    float t2 = t * t, t3 = t2 * t;
    br_v3 r;
    r.x = 0.5f * (2 * p1.x + (p2.x - p0.x) * t + (2 * p0.x - 5 * p1.x + 4 * p2.x - p3.x) * t2 + (3 * p1.x - p0.x - 3 * p2.x + p3.x) * t3);
    r.y = 0.5f * (2 * p1.y + (p2.y - p0.y) * t + (2 * p0.y - 5 * p1.y + 4 * p2.y - p3.y) * t2 + (3 * p1.y - p0.y - 3 * p2.y + p3.y) * t3);
    r.z = 0.5f * (2 * p1.z + (p2.z - p0.z) * t + (2 * p0.z - 5 * p1.z + 4 * p2.z - p3.z) * t2 + (3 * p1.z - p0.z - 3 * p2.z + p3.z) * t3);
    return r;
}

// The camera on its path at the engine's time; the path ends (and the last
// key holds) after the last key unless it loops.
static void br__path_step(br_engine *e, br__view *v)
{
    int32_t n = v->path_n;
    float const *T = v->path_t;
    double tt = e->now - v->path_t0;
    float len = T[n - 1] - T[0];
    if (v->path_loop && len > 0) {
        tt = fmod(tt, (double)len);
        if (tt < 0) tt += len;
    }
    float t = T[0] + (float)tt;
    if (!v->path_loop && t >= T[n - 1]) {
        v->cam = v->path[n - 1];
        br__path_free(e, v);
        return;
    }
    if (t <= T[0]) { v->cam = v->path[0]; return; }
    int32_t i = 0;
    while (i < n - 2 && t >= T[i + 1]) i++;
    float s = (t - T[i]) / (T[i + 1] - T[i]);
    br_camera const *K = v->path;
    int32_t a = v->path_loop ? (i + n - 2) % (n - 1) : BR__MAX(i - 1, 0);   // a loop's first and last keys are one place
    int32_t d = v->path_loop ? (i + 2) % (n - 1) : BR__MIN(i + 2, n - 1);
    br_camera c = K[i + 1];
    c.position = br__catmull(K[a].position, K[i].position, K[i + 1].position, K[d].position, s);
    c.target = br__catmull(K[a].target, K[i].target, K[i + 1].target, K[d].target, s);
    c.fov = K[i].fov + (K[i + 1].fov - K[i].fov) * s;
    c.ortho = K[i].ortho + (K[i + 1].ortho - K[i].ortho) * s;
    v->cam = c;
}

static void br__cam_step(br_engine *e, br__view *v)
{
    if (v->path) { br__path_step(e, v); return; }
    if (v->glide <= 0) return;
    float s = (float)((e->now - v->glide_t0) / v->glide);
    if (s >= 1) {
        v->cam = v->cam_to;
        v->glide = 0;
        return;
    }
    v->cam = br__cam_mix(v->cam_from, v->cam_to, br__ease(BR_EASE_INOUT, s));
}

br_camera br_orbit(br_camera c, float dx, float dy, float zoom)
{
    c = br__cam_fill(c);
    br_v3 off = br__sub(c.position, c.target);
    float r = br__len(off);
    float yaw = atan2f(off.x, off.z) - dx;
    float pitch = asinf(BR__CLAMP(off.y / r, -1.0f, 1.0f)) + dy;
    pitch = BR__CLAMP(pitch, -1.55f, 1.55f);
    if (zoom > 0) r *= zoom;
    c.position = br__add(c.target, br__mul(br__v3(sinf(yaw) * cosf(pitch), sinf(pitch), cosf(yaw) * cosf(pitch)), r));
    if (c.ortho > 0 && zoom > 0) c.ortho *= zoom;
    return c;
}

br_camera br_frame_box(br_camera c, br_v3 lo, br_v3 hi, float aspect)
{
    c = br__cam_fill(c);
    br_v3 ctr = br__mul(br__add(lo, hi), 0.5f);
    float rad = br__len(br__sub(hi, lo)) * 0.5f;
    if (rad <= 0) rad = 1;
    br_v3 dir = br__norm(br__sub(c.position, c.target));
    float fy = c.fov * 0.5f, fx = atanf(tanf(fy) * (aspect > 0 ? aspect : 1));
    float dist = rad / sinf(BR__MIN(fx, fy)) * 1.05f;
    c.target = ctr;
    c.position = br__add(ctr, br__mul(dir, dist));
    if (c.ortho > 0) c.ortho = rad * 2.1f;
    if (c.far > 0 && c.far < dist + rad * 2) c.far = dist + rad * 2;
    return c;
}

// The matrices a view draws with: jit offsets the projection by a
// fraction of a pixel (refinement).
typedef struct {
    br_m4  view, proj, vp, ivp;
    br_v3  eye, fwd;
    float  near, far, aspect;
    int32_t w, h;
} br__cammats;

static br__cammats br__cammat(br__view *v, int32_t w, int32_t h, float jx, float jy)
{
    br__cammats m;
    br_camera c = br__cam_fill(v->cam);
    m.w = w;
    m.h = h;
    m.aspect = (float)w / (float)(h > 0 ? h : 1);
    m.eye = c.position;
    m.fwd = br__norm(br__sub(c.target, c.position));
    m.near = c.near;
    m.far = c.far;
    m.view = br__lookat(c.position, c.target, c.up);
    if (c.ortho > 0) {
        float far = c.far > 0 ? c.far : 10000;
        m.proj = br__ortho_rev(c.ortho * 0.5f * m.aspect, c.ortho * 0.5f, -far, far);
        m.near = -far;
        m.far = far;
    } else {
        m.proj = br__persp(c.fov, m.aspect, c.near, c.far);
    }
    m.proj.m[8] += 2 * jx / (float)w;
    m.proj.m[9] += 2 * jy / (float)h;
    if (c.ortho > 0) {
        m.proj.m[12] += 2 * jx / (float)w;
        m.proj.m[13] += 2 * jy / (float)h;
    }
    m.vp = br_m4_mul(m.proj, m.view);
    m.ivp = br__m4inv(&m.vp);
    return m;
}

// The ray through pixel (x, y) from the top left.
static void br__ray(br__cammats const *m, float x, float y, br_v3 *o, br_v3 *d)
{
    float nx = 2 * x / (float)m->w - 1, ny = 1 - 2 * y / (float)m->h;
    br_v4 a = br__v4(nx, ny, 1, 1);   // the near plane (reversed: 1 is near): an orthographic ray's origin
    float const *q = m->ivp.m;
    float wa = q[3] * a.x + q[7] * a.y + q[11] * a.z + q[15];
    br_v3 pa = br__mul(br__v3(q[0] * a.x + q[4] * a.y + q[8] * a.z + q[12], q[1] * a.x + q[5] * a.y + q[9] * a.z + q[13],
                              q[2] * a.x + q[6] * a.y + q[10] * a.z + q[14]), 1 / wa);
    // the direction from the projection and the view's rotation alone, as
    // the sky shader: the difference of two points unprojected near the
    // eye loses its precision when the eye is far from the origin
    float const *P = m->proj.m, *V = m->view.m;
    br_v3 dv = P[15] != 0 ? br__v3(0, 0, -1) : br__v3((nx + P[8]) / P[0], (ny + P[9]) / P[5], -1);
    *d = br__norm(br__v3(V[0] * dv.x + V[1] * dv.y + V[2] * dv.z, V[4] * dv.x + V[5] * dv.y + V[6] * dv.z,
                         V[8] * dv.x + V[9] * dv.y + V[10] * dv.z));
    *o = m->proj.m[15] == 0 ? m->eye : pa;   // perspective: from the eye itself
}

br_v3 br_project(br_engine *e, br_view vh, br_v3 p)
{
    br__view *v = br__viewp(e, vh);
    if (!v) return br__v3(0, 0, -1);
    br__cammats m = br__cammat(v, v->d.width, v->d.height, 0, 0);
    float const *q = m.vp.m;
    float x = q[0] * p.x + q[4] * p.y + q[8] * p.z + q[12], y = q[1] * p.x + q[5] * p.y + q[9] * p.z + q[13];
    float w = q[3] * p.x + q[7] * p.y + q[11] * p.z + q[15];
    float dz = br__dot(br__sub(p, m.eye), m.fwd);
    if (w == 0) w = 1e-9f;
    return br__v3((x / w * 0.5f + 0.5f) * (float)m.w, (0.5f - y / w * 0.5f) * (float)m.h, dz);
}

// ----------------------------------------------------------------------
// Picking: a BVH per mesh, built on first use
// ----------------------------------------------------------------------


static br__bvh *br__bvh_build(br_engine *e, br__mesh *m)
{
    int32_t nt = m->icount / 3;
    if (nt <= 0) return 0;
    br__bvh *b = (br__bvh *)br__heap_alloc(e->arena, &e->heap, (iz)sizeof(br__bvh));
    if (!b) return 0;
    b->tri = (uint32_t *)br__heap_alloc(e->arena, &e->heap, (iz)nt * 4);
    b->n = (br__bnode *)br__heap_alloc(e->arena, &e->heap, (iz)nt * 2 * (iz)sizeof(br__bnode));
    br_mark mk = br_save(e->arena);
    br_v3 *c = BR__NEW(e->arena, br_v3, nt);
    int32_t *stack = BR__NEW(e->arena, int32_t, 2 * nt + 2);
    if (!b->tri || !b->n || !c || !stack) { br_reset(e->arena, mk); return 0; }
    for (int32_t t = 0; t < nt; t++) {
        b->tri[t] = (uint32_t)t;
        br_v3 p0 = m->cpu_pos[m->cpu_idx[3 * t]], p1 = m->cpu_pos[m->cpu_idx[3 * t + 1]], p2 = m->cpu_pos[m->cpu_idx[3 * t + 2]];
        c[t] = br__mul(br__add(br__add(p0, p1), p2), 1.0f / 3);
    }
    b->nn = 1;
    b->n[0].first = 0;
    b->n[0].count = nt;
    int32_t top = 0;
    stack[top++] = 0;
    while (top) {
        br__bnode *nd = &b->n[stack[--top]];
        br_v3 lo = br__v3(1e30f, 1e30f, 1e30f), hi = br__v3(-1e30f, -1e30f, -1e30f);
        br_v3 clo = lo, chi = hi;
        for (int32_t k = nd->first; k < nd->first + nd->count; k++) {
            uint32_t t = b->tri[k];
            for (int j = 0; j < 3; j++) {
                br_v3 p = m->cpu_pos[m->cpu_idx[3 * t + (uint32_t)j]];
                lo = br__vmin(lo, p);
                hi = br__vmax(hi, p);
            }
            clo = br__vmin(clo, c[t]);
            chi = br__vmax(chi, c[t]);
        }
        nd->lo = lo;
        nd->hi = hi;
        if (nd->count <= 4) continue;
        br_v3 ext = br__sub(chi, clo);
        int ax = ext.x > ext.y && ext.x > ext.z ? 0 : ext.y > ext.z ? 1 : 2;
        float mid = ax == 0 ? (clo.x + chi.x) / 2 : ax == 1 ? (clo.y + chi.y) / 2 : (clo.z + chi.z) / 2;
        int32_t i = nd->first, j = nd->first + nd->count - 1;
        while (i <= j) {
            br_v3 q = c[b->tri[i]];
            float v = ax == 0 ? q.x : ax == 1 ? q.y : q.z;
            if (v < mid) i++;
            else { uint32_t t = b->tri[i]; b->tri[i] = b->tri[j]; b->tri[j] = t; j--; }
        }
        int32_t nl = i - nd->first;
        if (nl == 0 || nl == nd->count) nl = nd->count / 2;   // all centres equal
        int32_t l = b->nn;
        b->nn += 2;
        b->n[l].first = nd->first;
        b->n[l].count = nl;
        b->n[l + 1].first = nd->first + nl;
        b->n[l + 1].count = nd->count - nl;
        nd->left = l;
        nd->count = 0;
        stack[top++] = l;
        stack[top++] = l + 1;
    }
    br_reset(e->arena, mk);
    return b;
}

static b32 br__ray_box(br_v3 o, br_v3 inv, br_v3 lo, br_v3 hi, float best)
{
    float t1 = (lo.x - o.x) * inv.x, t2 = (hi.x - o.x) * inv.x;
    float tmin = BR__MIN(t1, t2), tmax = BR__MAX(t1, t2);
    t1 = (lo.y - o.y) * inv.y; t2 = (hi.y - o.y) * inv.y;
    tmin = BR__MAX(tmin, BR__MIN(t1, t2)); tmax = BR__MIN(tmax, BR__MAX(t1, t2));
    t1 = (lo.z - o.z) * inv.z; t2 = (hi.z - o.z) * inv.z;
    tmin = BR__MAX(tmin, BR__MIN(t1, t2)); tmax = BR__MIN(tmax, BR__MAX(t1, t2));
    return tmax >= BR__MAX(tmin, 0.0f) && tmin < best;
}

// Moller-Trumbore, both faces.
static float br__ray_tri(br_v3 o, br_v3 d, br_v3 a, br_v3 b, br_v3 c)
{
    br_v3 e1 = br__sub(b, a), e2 = br__sub(c, a), p = br__cross(d, e2);
    float det = br__dot(e1, p);
    if (fabsf(det) < 1e-20f) return -1;
    float inv = 1 / det;
    br_v3 t = br__sub(o, a);
    float u = br__dot(t, p) * inv;
    if (u < 0 || u > 1) return -1;
    br_v3 q = br__cross(t, e1);
    float v = br__dot(d, q) * inv;
    if (v < 0 || u + v > 1) return -1;
    return br__dot(e2, q) * inv;
}

int32_t br_raycast(br_engine *e, br_v3 o, br_v3 d, uint32_t layers, br_hit *hit)
{
    if (!e) return 0;
    if (e->topo_dirty || e->drawable_dirty || e->any_dirty) br__world_update(e);
    d = br__norm(d);
    br_v3 inv = br__v3(1 / d.x, 1 / d.y, 1 / d.z);
    float best = 1e30f;
    int32_t bnode = -1, btri = -1;
    br_v3 bn = br__v3(0, 1, 0);
    if (!layers) layers = ~0u;
    for (int32_t k = 0; k < e->ndrawable; k++) {
        if ((k & 63) == 0 && !br__ray_box(o, inv, e->blo[k / 64], e->bhi[k / 64], best)) { k += 63; continue; }
        int32_t i = (int32_t)e->drawable[k];
        if (e->hidden[i] || (e->flags[i] & BR_NO_PICK) || !(e->layers[i] & layers)) continue;
        if (!br__ray_box(o, inv, e->wlo[i], e->whi[i], best)) continue;
        br__mesh *m = &e->meshv[e->mesh[i]];
        if (m->lines || !m->cpu_pos) continue;
        if (!m->bvh) m->bvh = br__bvh_build(e, m);
        if (!m->bvh) continue;
        // the ray in the mesh's space (distances stay world distances:
        // the direction is not renormalized)
        br_m4 w = br__world_m4(e, i), wi = br__m4inv(&w);
        br_v3 lo_ = br_m4_point(&wi, o), ld = br__m4dir(&wi, d);
        br_v3 linv = br__v3(1 / ld.x, 1 / ld.y, 1 / ld.z);
        int32_t stack[64], top = 0;
        stack[top++] = 0;
        while (top) {
            br__bnode *nd = &m->bvh->n[stack[--top]];
            if (!br__ray_box(lo_, linv, nd->lo, nd->hi, best)) continue;
            if (nd->count) {
                for (int32_t j = nd->first; j < nd->first + nd->count; j++) {
                    uint32_t t = m->bvh->tri[j];
                    br_v3 a = m->cpu_pos[m->cpu_idx[3 * t]], b = m->cpu_pos[m->cpu_idx[3 * t + 1]], c = m->cpu_pos[m->cpu_idx[3 * t + 2]];
                    float h = br__ray_tri(lo_, ld, a, b, c);
                    if (h > 0 && h < best) {
                        best = h;
                        bnode = i;
                        btri = (int32_t)t;
                        bn = br__norm(br__cross(br__sub(b, a), br__sub(c, a)));
                        // the normal to world: inverse transpose
                        br_v3 wn = br__v3(wi.m[0] * bn.x + wi.m[1] * bn.y + wi.m[2] * bn.z,
                                          wi.m[4] * bn.x + wi.m[5] * bn.y + wi.m[6] * bn.z,
                                          wi.m[8] * bn.x + wi.m[9] * bn.y + wi.m[10] * bn.z);
                        bn = br__norm(wn);
                    }
                }
            } else if (top < 62) {
                stack[top++] = nd->left;
                stack[top++] = nd->left + 1;
            }
        }
    }
    if (bnode < 0) return 0;
    if (hit) {
        hit->node.id = br__handle(&e->nodes, bnode);
        hit->user = e->user[bnode];
        hit->distance = best;
        hit->position = br__add(o, br__mul(d, best));
        hit->normal = br__dot(bn, d) > 0 ? br__mul(bn, -1) : bn;
        hit->triangle = btri;
    }
    return 1;
}

int32_t br_pick(br_engine *e, br_view vh, float x, float y, br_hit *hit)
{
    br__view *v = br__viewp(e, vh);
    if (!v) return 0;
    br__cammats m = br__cammat(v, v->d.width, v->d.height, 0, 0);
    br_v3 o, d;
    br__ray(&m, x, y, &o, &d);
    return br_raycast(e, o, d, v->d.layers ? v->d.layers : ~0u, hit);
}

// ----------------------------------------------------------------------
// The short way
// ----------------------------------------------------------------------

br_mat br_paint(br_engine *e, uint32_t rgb, float roughness, float metallic)
{
    br_matdesc d;
    memset(&d, 0, sizeof d);
    d.color = br_rgb(rgb);
    d.roughness = roughness;
    d.metallic = metallic;
    if (!e) { br_mat none = {0}; return none; }
    return br_mat_make(e, &d);
}

br_node br_add(br_engine *e, br_mesh mesh, br_mat mat, br_v3 position)
{
    br_nodedesc d;
    memset(&d, 0, sizeof d);
    d.mesh = mesh;
    d.mat = mat;
    d.position = position;
    if (!e) { br_node none = {0}; return none; }
    return br_node_make(e, &d);
}

void br_spin(br_engine *e, br_node n, br_v3 rate)
{
    br_motion m;
    if (!e) return;
    memset(&m, 0, sizeof m);
    m.kind = BR_RATE;
    m.start = e->now;
    m.rate = br__v4(rate.x, rate.y, rate.z, 0);   // from (0,0,0,0): as shown now
    br_move(e, n, BR_ROT, &m);
}

void br_bob(br_engine *e, br_node n, br_v3 amp, float period)
{
    br_motion m;
    if (!e) return;
    memset(&m, 0, sizeof m);
    m.kind = BR_WAVE;
    m.start = e->now;
    m.from = br_shown(e, n, BR_POS);
    m.amp = br__v4(amp.x, amp.y, amp.z, 0);
    m.period = period > 0 ? period : 1;
    br_move(e, n, BR_POS, &m);
}

void br_glide(br_engine *e, br_node n, br_v3 position, float seconds)
{
    br_motion m;
    if (!e) return;
    memset(&m, 0, sizeof m);
    m.kind = seconds > 0 ? BR_TWEEN : BR_HOLD;
    m.start = e->now;
    m.to = br__v4(position.x, position.y, position.z, 0);
    m.duration = seconds;
    m.ease = BR_EASE_INOUT;
    m.blend = seconds > 0 ? BR__MIN(seconds * 0.5f, 0.25f) : 0;   // no kink when it replaces one
    br_move(e, n, BR_POS, &m);
}

br_light br_sun(br_engine *e, br_v3 direction)
{
    br_lightdesc d;
    memset(&d, 0, sizeof d);
    d.kind = BR_SUN;
    d.direction = direction;
    d.color = br__v3(1, 0.96f, 0.90f);   // sunlight, slightly warm against the sky
    d.intensity = 3;
    d.shadows = 1;
    if (!e) { br_light none = {0}; return none; }
    return br_light_make(e, &d);
}

br_view br_main_view(br_engine *e)
{
    br_view v = {0};
    if (!e) return v;
    for (int32_t s = 1; s <= e->views.hi; s++)
        if (e->views.gen[s] & 1) { v.id = br__handle(&e->views, s); break; }
    return v;
}

void br_look(br_engine *e, br_v3 eye, br_v3 target)
{
    br_view v = br_main_view(e);
    if (!v.id) return;
    br_camera c = br_view_get_camera(e, v);
    c.position = eye;
    c.target = target;
    br_view_set_camera(e, v, &c, 0);
}

// ======================================================================
// Backend: OpenGL 4.5 core
// ======================================================================
//
// Everything the renderer asks of the GPU goes through this section:
// buffers, textures, framebuffers, programs, state, draws. A Vulkan or
// Metal backend would replace it (and translate the GLSL in shaders/).

// BEGIN GLSL (generated by tools/embed.py from shaders/; edit those)
static char const *const br__glsl_ao_frag[] = {
    "// Ambient occlusion at half size from the prepass depth: positions\n"
    "// rebuilt from depth, the normal from the flatter neighbours, a hemisphere\n"
    "// of samples (rotated per pixel and per refinement frame); each sample\n"
    "// occludes by how far it is buried, ramped (not a step), and only within\n"
    "// range. Output: (occlusion, view depth) for the blur.\n"
    "in vec2 v_uv;\n"
    "layout(location = 0) out vec4 o_color;\n"
    "layout(binding = 4) uniform sampler2D br_depth;\n"
    "uniform float u_radius;\n"
    "uniform vec2 u_src_px;   // 1 / the depth texture's size\n"
    "uniform int u_samples;   // NS: a uniform, so compilers keep the loop (unrolled, it compiled 2x slower)\n"
    "\n"
    "// Depth, filtered: planes stay planes. (GLSL ES 3.00: depth textures are\n"
    "// not filterable, so the four texels are read and mixed here.)\n"
    "float br_depth_at(vec2 uv)\n"
    "{\n"
    "#ifdef BR_ES\n"
    "    vec2 sz = vec2(textureSize(br_depth, 0)), t = uv * sz - 0.5, f = fract(t);\n"
    "    ivec2 i = ivec2(floor(t)), hi = ivec2(sz) - 1;\n"
    "    float a = texelFetch(br_depth, clamp(i, ivec2(0), hi), 0).r;\n"
    "    float b = texelFetch(br_depth, clamp(i + ivec2(1, 0), ivec2(0), hi), 0).r;\n"
    "    float c = texelFetch(br_depth, clamp(i + ivec2(0, 1), ivec2(0), hi), 0).r;\n"
    "    float d = texelFetch(br_depth, clamp(i + ivec2(1, 1), ivec2(0), hi), 0).r;\n"
    "    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);\n"
    "#else\n"
    "    return textureLod(br_depth, uv, 0.0).r;\n"
    "#endif\n"
    "}\n"
    "\n"
    "// View-space position from depth with the projection's own terms (no\n"
    "// matrix products): perspective zv = -P14 / (d + P10), x and y back\n"
    "// through the jittered projection; orthographic zv = (d - P14) / P10.\n"
    "vec3 br_vpos(vec2 uv)\n"
    "{\n"
    "    float d = br_depth_at(uv);\n"
    "    vec2 ndc = uv * 2.0 - 1.0;\n"
    "    if (u_proj[3][3] == 0.0) {\n"
    "        float zv = -u_proj[3][2] / (d + u_proj[2][2]);\n"
    "        return vec3(-zv * (ndc.x + u_proj[2][0]) / u_proj[0][0], -zv * (ndc.y + u_proj[2][1]) / u_proj[1][1], zv);\n"
    "    }\n"
    "    float zv = (d - u_proj[3][2]) / u_proj[2][2];\n"
    "    return vec3((ndc.x - u_proj[3][0]) / u_proj[0][0], (ndc.y - u_proj[3][1]) / u_proj[1][1], zv);\n"
    "}\n"
    "\n"
    "void main()\n"
    "{\n"
    "    vec2 uv = v_uv;\n"
    "    float z0 = br_depth_at(uv);\n"
    "    // nothing there: far (65504 is the largest half float; 1e6 would be\n"
    "    // infinity on some GPUs, and the blur would make NaN of it)\n"
    "    if (z0 <= 0.0) { o_color = vec4(1.0, 6e4, 0.0, 1.0); return; }\n"
    "    vec3 P = br_vpos(uv);\n"
    "    vec3 pr = br_vpos(uv + vec2(u_src_px.x, 0.0)) - P, pl = P - br_vpos(uv - vec2(u_src_px.x, 0.0));\n"
    "    vec3 pu = br_vpos(uv + vec2(0.0, u_src_px.y)) - P, pd = P - br_vpos(uv - vec2(0.0, u_src_px.y));\n"
    "    vec3 dx = abs(pr.z) < abs(pl.z) ? pr : pl, dy = abs(pu.z) < abs(pd.z) ? pu : pd;\n"
    "    vec3 N = normalize(cross(dx, dy));\n"
    "    if (dot(N, P) > 0.0) N = -N;\n"
    "    float ang = br_noise(gl_FragCoord.xy) * 6.2831853;\n"
    "    vec3 T = normalize(cross(N, abs(N.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0)));\n"
    "    vec3 B = cross(N, T);\n"
    "    vec3 T2 = T * cos(ang) + B * sin(ang), B2 = cross(N, T2);\n"
    "    float radius = u_radius;\n"
    "    float occ = 0.0;\n"
    "    const int NS = 8;\n",
    "    for (int i = 0; i < u_samples; i++) {\n"
    "        float f = (float(i) + 0.5) / float(NS);\n"
    "        float a = float(i) * 2.39996323;\n"
    "        float up = sqrt(f), side = sqrt(1.0 - f);\n"
    "        vec3 dir = T2 * (cos(a) * side) + B2 * (sin(a) * side) + N * up;\n"
    "        vec3 S = P + dir * radius * mix(0.15, 1.0, f * f);\n"
    "        vec4 c = u_proj * vec4(S, 1.0);\n"
    "        vec2 su = c.xy / c.w * 0.5 + 0.5;\n"
    "        if (any(lessThan(su, vec2(0.0))) || any(greaterThan(su, vec2(1.0)))) continue;\n"
    "        vec3 Q = br_vpos(su);\n"
    "        float buried = Q.z - S.z;\n"
    "        float range = smoothstep(0.0, 1.0, radius / max(abs(P.z - Q.z), 1e-4));\n"
    "        float bias = 0.03 * radius + 0.002 * -P.z;\n"
    "        occ += smoothstep(bias, bias + 0.2 * radius, buried) * range;\n"
    "    }\n"
    "    o_color = vec4(pow(clamp(1.0 - occ / float(NS), 0.0, 1.0), 1.5), -P.z, 0.0, 1.0);\n"
    "}\n"
    "\n",
    0};
static char const *const br__glsl_aoblur_frag[] = {
    "// The occlusion blurred over 4x4, weighted by depth along the surface's\n"
    "// own slope, so it stays on its surface and the per-pixel rotation's\n"
    "// pattern is averaged away.\n"
    "in vec2 v_uv;\n"
    "layout(location = 0) out vec4 o_color;\n"
    "layout(binding = 4) uniform sampler2D br_src;\n"
    "\n"
    "void main()\n"
    "{\n"
    "    ivec2 t = ivec2(gl_FragCoord.xy), hs = textureSize(br_src, 0) - 1;\n"
    "    float zc = texelFetch(br_src, t, 0).g;\n"
    "    float r = texelFetch(br_src, min(t + ivec2(1, 0), hs), 0).g - zc, l = zc - texelFetch(br_src, max(t - ivec2(1, 0), 0), 0).g;\n"
    "    float u = texelFetch(br_src, min(t + ivec2(0, 1), hs), 0).g - zc, d = zc - texelFetch(br_src, max(t - ivec2(0, 1), 0), 0).g;\n"
    "    vec2 g = vec2(abs(r) < abs(l) ? r : l, abs(u) < abs(d) ? u : d);\n"
    "    float s = 0.0, w = 0.0;\n"
    "    for (int y = -2; y < 2; y++)\n"
    "        for (int x = -2; x < 2; x++) {\n"
    "            ivec2 q = clamp(t + ivec2(x, y), ivec2(0), hs);\n"
    "            vec2 v = texelFetch(br_src, q, 0).rg;\n"
    "            float k = max(0.0, 1.0 - abs(v.y - zc - dot(g, vec2(q - t))) / (0.03 * zc + 0.003)) + (x == 0 && y == 0 ? 1e-3 : 0.0);\n"
    "            s += v.x * k;\n"
    "            w += k;\n"
    "        }\n"
    "    o_color = vec4(s / w, zc, 0.0, 1.0);\n"
    "}\n"
    "\n",
    0};
static char const *const br__glsl_bloomdown_frag[] = {
    "// Bloom, down: a 13-tap filter (Jimenez, Call of Duty), the first level\n"
    "// weighting each group by 1/(1 + luma) so single bright pixels do not\n"
    "// flicker.\n"
    "in vec2 v_uv;\n"
    "layout(location = 0) out vec4 o_color;\n"
    "layout(binding = 4) uniform sampler2D br_src;\n"
    "uniform int u_first;\n"
    "uniform vec2 u_src_px;   // 1 / the source's size\n"
    "#ifndef BR_ES\n"
    "layout(binding = 7) uniform sampler2DMS br_ms;\n"
    "#endif\n"
    "uniform int u_ms;        // first level from the multisampled picture\n"
    "\n"
    "vec3 br_t(vec2 o) { return textureLod(br_src, v_uv + o * u_src_px, 0.0).rgb; }\n"
    "float br_k(vec3 c) { return 1.0; }\n"
    "\n"
    "// The first level, a quarter of the picture's size: four taps, each the\n"
    "// middle of a 2x2 block of a 4x4 (bilinear on a plain picture, sample 0\n"
    "// of a multisampled one), each weighted by 1/(1 + luma) (Karis) so a lone\n"
    "// bright pixel cannot flicker.\n"
    "vec3 br_first()\n"
    "{\n"
    "    vec3 s = vec3(0.0);\n"
    "    float w = 0.0;\n"
    "    for (int i = 0; i < 4; i++) {\n"
    "        vec2 o = vec2((i & 1) == 0 ? -1.0 : 1.0, (i & 2) == 0 ? -1.0 : 1.0);\n"
    "        vec3 c;\n"
    "#ifndef BR_ES\n"
    "        if (u_ms != 0) c = texelFetch(br_ms, ivec2(v_uv / u_src_px + o), 0).rgb;\n"
    "        else\n"
    "#endif\n"
    "        c = textureLod(br_src, v_uv + o * u_src_px, 0.0).rgb;\n"
    "        float k = 1.0 / (1.0 + dot(c, vec3(0.2126, 0.7152, 0.0722)));\n"
    "        s += c * k;\n"
    "        w += k;\n"
    "    }\n"
    "    return s / w;\n"
    "}\n"
    "\n"
    "void main()\n"
    "{\n"
    "    if (u_first != 0) { o_color = vec4(br_first(), 1.0); return; }\n"
    "    vec3 a = br_t(vec2(-2, 2)), b = br_t(vec2(0, 2)), c = br_t(vec2(2, 2));\n"
    "    vec3 d = br_t(vec2(-2, 0)), e = br_t(vec2(0, 0)), f = br_t(vec2(2, 0));\n"
    "    vec3 g = br_t(vec2(-2, -2)), h = br_t(vec2(0, -2)), i = br_t(vec2(2, -2));\n"
    "    vec3 j = br_t(vec2(-1, 1)), k = br_t(vec2(1, 1)), l = br_t(vec2(-1, -1)), m = br_t(vec2(1, -1));\n"
    "    vec3 g0 = (j + k + l + m) * 0.25, g1 = (a + b + d + e) * 0.25, g2 = (b + c + e + f) * 0.25;\n"
    "    vec3 g3 = (d + e + g + h) * 0.25, g4 = (e + f + h + i) * 0.25;\n"
    "    float w0 = br_k(g0) * 0.5, w1 = br_k(g1) * 0.125, w2 = br_k(g2) * 0.125, w3 = br_k(g3) * 0.125, w4 = br_k(g4) * 0.125;\n"
    "    vec3 s = (g0 * w0 + g1 * w1 + g2 * w2 + g3 * w3 + g4 * w4) / (w0 + w1 + w2 + w3 + w4);\n"
    "    o_color = vec4(s, 1.0);\n"
    "}\n"
    "\n",
    0};
static char const *const br__glsl_bloomup_frag[] = {
    "// Bloom, up: a 3x3 tent of the smaller level, added onto the larger.\n"
    "in vec2 v_uv;\n"
    "layout(location = 0) out vec4 o_color;\n"
    "layout(binding = 4) uniform sampler2D br_src;\n"
    "uniform vec2 u_src_px;\n"
    "\n"
    "void main()\n"
    "{\n"
    "    vec2 o = u_src_px;\n"
    "    vec3 s = textureLod(br_src, v_uv, 0.0).rgb * 4.0;\n"
    "    s += (textureLod(br_src, v_uv + vec2(-o.x, 0.0), 0.0).rgb + textureLod(br_src, v_uv + vec2(o.x, 0.0), 0.0).rgb +\n"
    "          textureLod(br_src, v_uv + vec2(0.0, -o.y), 0.0).rgb + textureLod(br_src, v_uv + vec2(0.0, o.y), 0.0).rgb) * 2.0;\n"
    "    s += textureLod(br_src, v_uv + vec2(-o.x, -o.y), 0.0).rgb + textureLod(br_src, v_uv + vec2(o.x, -o.y), 0.0).rgb +\n"
    "         textureLod(br_src, v_uv + vec2(-o.x, o.y), 0.0).rgb + textureLod(br_src, v_uv + vec2(o.x, o.y), 0.0).rgb;\n"
    "    o_color = vec4(s / 16.0, 1.0);\n"
    "}\n"
    "\n",
    0};
static char const *const br__glsl_common_glsl[] = {
    "// Shared by every brayer shader: the frame's values, the scene's buffers,\n"
    "// color, BRDF and sky functions.\n"
    "\n"
    "layout(std140, binding = 0) uniform BrFrame {\n"
    "    mat4 u_vp, u_view, u_proj, u_ivp;\n"
    "    mat4 u_shadow[4];\n"
    "    vec4 u_eye;          // xyz, time\n"
    "    vec4 u_sun_dir;      // toward the sun, w: 1 if there is a sun\n"
    "    vec4 u_sun_color;    // rgb * intensity, w: shadows (1) or not\n"
    "    vec4 u_viewport;     // w, h, 1/w, 1/h\n"
    "    vec4 u_cluster;      // nx, ny, nz, z slice scale\n"
    "    vec4 u_cluster2;     // near, tile width px, tile height px, z slice bias\n"
    "    vec4 u_splits;       // cascade far ends, view depth\n"
    "    vec4 u_shadowp;      // 1/size, cascades, normal bias, 1/spot atlas size\n"
    "    vec4 u_texel;        // world size of a shadow texel per cascade\n"
    "    vec4 u_env;          // specular mips, -, exposure, ao strength\n"
    "    vec4 u_fog;          // density, height, falloff, on\n"
    "    vec4 u_fog_color;\n"
    "    vec4 u_sh[9];\n"
    "    vec4 u_sky_zen, u_sky_hor, u_sky_gnd;\n"
    "    vec4 u_misc;         // tonemap, direct out, refine index, ao on\n"
    "    vec4 u_jitter;       // noise offset (refinement), -, -, -\n"
    "    vec4 u_grid;         // step, -, -, -\n"
    "    vec4 u_grid_color;\n"
    "    vec4 u_outline[3];\n"
    "    vec4 u_outline_p;    // width px, -, -, -\n"
    "    vec4 u_fwd;          // camera forward, -\n"
    "    vec4 u_bloom;        // strength, -, -, -\n"
    "    vec4 u_grade;        // saturation, contrast, vignette, any grading (0 or 1)\n"
    "    vec4 u_gain;         // white balance multipliers\n"
    "    vec4 u_es;           // GLES3 profile: texel offsets of the light indices, lights, materials, node slots\n"
    "};\n"
    "\n"
    "struct BrInst { vec4 r0, r1, r2; uvec4 m; };            // m: mat, flags, tint\n"
    "struct BrMat {\n"
    "    vec4 color, emissive, pbr, misc;\n"
    "    uvec4 tex, tex2;\n"
    "    vec4 params[2];\n"
    "};\n"
    "struct BrLight { vec4 pos, color, dir, spot, shadow; };   // shadow: first tile, -, -, on\n"
    "#ifdef BR_ES\n"
    "// GLSL ES 3.00 (WebGL 2) has no storage buffers: the same records are\n"
    "// texels of two unsigned integer textures, 2048 texels a row. br_scene:\n"
    "// the instances (4 texels each), then the materials (8, from u_es.z);\n"
    "// br_framedata, written every frame: the clusters (two to a texel), the\n"
    "// lights (5 texels each, from u_es.y), the light indices (four to a\n"
    "// texel, from u_es.x). The shadow matrices are a uniform block.\n"
    "layout(binding = 16) uniform highp usampler2D br_scene;\n"
    "layout(binding = 17) uniform highp usampler2D br_framedata;\n"
    "layout(std140, binding = 1) uniform BrShadowMats { mat4 br_shadowmats[16]; };   // per atlas tile\n"
    "uvec4 br_texel(highp usampler2D s, int i) { return texelFetch(s, ivec2(i & 2047, i >> 11), 0); }\n"
    "BrInst br_inst_at(uint i)\n"
    "{\n"
    "    int b = int(i) * 4;\n"
    "    BrInst r;\n"
    "    r.r0 = uintBitsToFloat(br_texel(br_scene, b));\n"
    "    r.r1 = uintBitsToFloat(br_texel(br_scene, b + 1));\n"
    "    r.r2 = uintBitsToFloat(br_texel(br_scene, b + 2));\n"
    "    r.m = br_texel(br_scene, b + 3);\n"
    "    return r;\n"
    "}\n"
    "BrMat br_mat_at(uint i)\n"
    "{\n"
    "    int b = int(u_es.z) + int(i) * 8;\n"
    "    BrMat r;\n",
    "    r.color = uintBitsToFloat(br_texel(br_scene, b));\n"
    "    r.emissive = uintBitsToFloat(br_texel(br_scene, b + 1));\n"
    "    r.pbr = uintBitsToFloat(br_texel(br_scene, b + 2));\n"
    "    r.misc = uintBitsToFloat(br_texel(br_scene, b + 3));\n"
    "    r.tex = br_texel(br_scene, b + 4);\n"
    "    r.tex2 = br_texel(br_scene, b + 5);\n"
    "    r.params[0] = uintBitsToFloat(br_texel(br_scene, b + 6));\n"
    "    r.params[1] = uintBitsToFloat(br_texel(br_scene, b + 7));\n"
    "    return r;\n"
    "}\n"
    "BrLight br_light_at(uint i)\n"
    "{\n"
    "    int b = int(u_es.y) + int(i) * 5;\n"
    "    BrLight r;\n"
    "    r.pos = uintBitsToFloat(br_texel(br_framedata, b));\n"
    "    r.color = uintBitsToFloat(br_texel(br_framedata, b + 1));\n"
    "    r.dir = uintBitsToFloat(br_texel(br_framedata, b + 2));\n"
    "    r.spot = uintBitsToFloat(br_texel(br_framedata, b + 3));\n"
    "    r.shadow = uintBitsToFloat(br_texel(br_framedata, b + 4));\n"
    "    return r;\n"
    "}\n"
    "uvec2 br_cluster_at(int i)\n"
    "{\n"
    "    uvec4 t = br_texel(br_framedata, i >> 1);\n"
    "    return (i & 1) == 0 ? t.xy : t.zw;\n"
    "}\n"
    "// the node slot of a draw's instance: the draw's root (its first slot)\n"
    "// plus the instance, four slots a texel\n"
    "uniform int u_root;\n"
    "uint br_slot_at(int k)\n"
    "{\n"
    "    uvec4 t = br_texel(br_framedata, int(u_es.w) + (k >> 2));\n"
    "    int c = k & 3;\n"
    "    return c == 0 ? t.x : c == 1 ? t.y : c == 2 ? t.z : t.w;\n"
    "}\n"
    "// a draw's root: u_root, or with multi-draw (WEBGL_multi_draw: the\n"
    "// vertex shaders of BR_MULTIDRAW) entry gl_DrawID of the batch's table of\n"
    "// roots, which follows the slots (u_root is where the batch's entries begin)\n"
    "#ifdef BR_MULTIDRAW\n"
    "#define BR_ROOT int(br_slot_at(u_root + gl_DrawID))\n"
    "#else\n"
    "#define BR_ROOT u_root\n"
    "#endif\n"
    "uint br_lidx_at(uint i)\n"
    "{\n"
    "    uvec4 t = br_texel(br_framedata, int(u_es.x) + int(i >> 2u));\n"
    "    uint k = i & 3u;\n"
    "    return k == 0u ? t.x : k == 1u ? t.y : k == 2u ? t.z : t.w;\n"
    "}\n"
    "#else\n"
    "layout(std430, binding = 1) readonly buffer BrInsts { BrInst br_inst[]; };\n"
    "layout(std430, binding = 2) readonly buffer BrMats { BrMat br_mats[]; };\n"
    "layout(std430, binding = 3) readonly buffer BrLights { BrLight br_lights[]; };\n"
    "layout(std430, binding = 4) readonly buffer BrClusters { uvec2 br_clusters[]; };\n"
    "layout(std430, binding = 5) readonly buffer BrLidx { uint br_lidx[]; };\n"
    "layout(std430, binding = 8) readonly buffer BrShadowMats { mat4 br_shadowmats[]; };   // per atlas tile\n"
    "#define br_inst_at(i) br_inst[i]\n"
    "#define br_mat_at(i) br_mats[i]\n"
    "#define br_light_at(i) br_lights[i]\n"
    "#define br_cluster_at(i) br_clusters[i]\n"
    "#define br_lidx_at(i) br_lidx[i]\n"
    "#endif\n"
    "\n"
    "const float BR_PI = 3.14159265358979;\n"
    "\n"
    "float br_time() { return u_eye.w; }\n"
    "\n"
    "vec3 br_srgb_to_linear(vec3 c)\n"
    "{\n"
    "    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));\n"
    "}\n"
    "\n"
    "vec3 br_linear_to_srgb(vec3 c)\n"
    "{\n"
    "    c = max(c, vec3(0.0));\n"
    "    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));\n"
    "}\n"
    "\n"
    "// Khronos PBR Neutral: colors up to about 0.8 come out as they went in,\n"
    "// so a chosen paint color is the color shown; highlights roll off.\n"
    "vec3 br_tone_neutral(vec3 c)\n"
    "{\n",
    "    float x = min(c.r, min(c.g, c.b));\n"
    "    float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;\n"
    "    c -= offset;\n"
    "    float peak = max(c.r, max(c.g, c.b));\n"
    "    const float start = 0.8 - 0.04, desat = 0.15;\n"
    "    if (peak < start) return c;\n"
    "    const float d = 1.0 - start;\n"
    "    float np = 1.0 - d * d / (peak + d - start);\n"
    "    c *= np / peak;\n"
    "    float g = 1.0 - 1.0 / (desat * (peak - np) + 1.0);\n"
    "    return mix(c, vec3(np), g);\n"
    "}\n"
    "\n"
    "vec3 br_tone_aces(vec3 x)   // Narkowicz's fit\n"
    "{\n"
    "    x *= 0.6;\n"
    "    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);\n"
    "}\n"
    "\n"
    "vec3 br_tonemap(vec3 c)\n"
    "{\n"
    "    c *= u_env.z;\n"
    "    int t = int(u_misc.x);\n"
    "    if (t == 1) return br_tone_aces(c);\n"
    "    if (t == 2) return clamp(c, 0.0, 1.0);\n"
    "    return br_tone_neutral(c);\n"
    "}\n"
    "\n"
    "// Interleaved gradient noise (Jimenez), offset per refinement frame.\n"
    "float br_noise(vec2 p)\n"
    "{\n"
    "    p += u_jitter.xy * 5.588238;\n"
    "    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));\n"
    "}\n"
    "\n"
    "// The procedural sky, as br__sky on the CPU, plus the sun's glow.\n"
    "vec3 br_sky_radiance(vec3 d, bool disk)\n"
    "{\n"
    "    vec3 c;\n"
    "    if (d.y >= 0.0) c = mix(u_sky_hor.rgb, u_sky_zen.rgb, sqrt(min(d.y, 1.0)));\n"
    "    else c = mix(u_sky_hor.rgb, u_sky_gnd.rgb, 1.0 - exp(d.y * 5.0));\n"
    "    if (disk && u_sun_dir.w > 0.0) {\n"
    "        float s = max(dot(d, u_sun_dir.xyz), 0.0);\n"
    "        c += u_sun_color.rgb * (pow(s, 600.0) * 0.6 + pow(s, 24.0) * 0.04);\n"
    "        c += u_sun_color.rgb * smoothstep(0.99995, 0.99999, s) * 40.0;\n"
    "    }\n"
    "    return c;\n"
    "}\n"
    "\n"
    "vec3 br_sh(vec3 n)\n"
    "{\n"
    "    return max(u_sh[0].rgb * 0.282095\n"
    "             + u_sh[1].rgb * 0.488603 * n.y + u_sh[2].rgb * 0.488603 * n.z + u_sh[3].rgb * 0.488603 * n.x\n"
    "             + u_sh[4].rgb * 1.092548 * n.x * n.y + u_sh[5].rgb * 1.092548 * n.y * n.z\n"
    "             + u_sh[6].rgb * 0.315392 * (3.0 * n.z * n.z - 1.0)\n"
    "             + u_sh[7].rgb * 1.092548 * n.x * n.z + u_sh[8].rgb * 0.546274 * (n.x * n.x - n.y * n.y), vec3(0.0));\n"
    "}\n"
    "\n"
    "// Filament's standard model.\n"
    "float br_D_GGX(float NoH, float a)\n"
    "{\n"
    "    float a2 = a * a, f = (NoH * a2 - NoH) * NoH + 1.0;\n"
    "    return a2 / (BR_PI * f * f);\n"
    "}\n"
    "\n"
    "float br_V_SmithGGXCorrelated(float NoV, float NoL, float a)\n"
    "{\n"
    "    float a2 = a * a;\n"
    "    float gv = NoL * sqrt(NoV * NoV * (1.0 - a2) + a2);\n"
    "    float gl = NoV * sqrt(NoL * NoL * (1.0 - a2) + a2);\n"
    "    return 0.5 / (gv + gl);\n"
    "}\n"
    "\n"
    "vec3 br_F_Schlick(vec3 f0, float VoH)\n"
    "{\n"
    "    float f = pow(1.0 - VoH, 5.0);\n"
    "    return f + f0 * (1.0 - f);\n"
    "}\n"
    "\n"
    "vec4 br_unpack(uint c)\n"
    "{\n"
    "    return vec4(float(c & 255u), float((c >> 8) & 255u), float((c >> 16) & 255u), float(c >> 24)) / 255.0;\n"
    "}\n"
    "\n",
    0};
static char const *const br__glsl_copy_frag[] = {
    "// The finished picture to the output, dithered by half a step of 8 bits\n"
    "// in sRGB (no banding in gradients); encoded here when the target is a\n"
    "// plain one (u_encode), else by the sRGB target itself.\n"
    "in vec2 v_uv;\n"
    "layout(location = 0) out vec4 o_color;\n"
    "layout(binding = 4) uniform sampler2D br_src;\n"
    "uniform int u_encode;\n"
    "\n"
    "void main()\n"
    "{\n"
    "    vec3 c = textureLod(br_src, v_uv, 0.0).rgb;\n"
    "    vec3 e = br_linear_to_srgb(c);\n"
    "    float n = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5;\n"
    "    e = clamp(e + n / 255.0, 0.0, 1.0);\n"
    "    o_color = vec4(u_encode != 0 ? e : br_srgb_to_linear(e), 1.0);\n"
    "}\n"
    "\n",
    0};
static char const *const br__glsl_dfg_comp[] = {
    "// The DFG table: for each (NoV, perceptual roughness), the directional\n"
    "// albedo of the specular lobe split as f0 * x + y (Karis' split sum),\n"
    "// with height-correlated Smith visibility as the shading uses.\n"
    "#ifdef BR_ES\n"
    "layout(location = 0) out vec4 o_color;   // GLSL ES 3.00: drawn over the 64x64 target\n"
    "#else\n"
    "layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;\n"
    "layout(rg16f, binding = 0) uniform writeonly image2D br_out;\n"
    "#endif\n"
    "\n"
    "vec2 br_hammersley(uint i, uint n)\n"
    "{\n"
    "    uint b = i;\n"
    "    b = (b << 16u) | (b >> 16u);\n"
    "    b = ((b & 0x55555555u) << 1u) | ((b & 0xAAAAAAAAu) >> 1u);\n"
    "    b = ((b & 0x33333333u) << 2u) | ((b & 0xCCCCCCCCu) >> 2u);\n"
    "    b = ((b & 0x0F0F0F0Fu) << 4u) | ((b & 0xF0F0F0F0u) >> 4u);\n"
    "    b = ((b & 0x00FF00FFu) << 8u) | ((b & 0xFF00FF00u) >> 8u);\n"
    "    return vec2(float(i) / float(n), float(b) * 2.3283064365386963e-10);\n"
    "}\n"
    "\n"
    "vec4 br_dfg(ivec2 g)\n"
    "{\n"
    "    float NoV = (float(g.x) + 0.5) / 64.0, pr = (float(g.y) + 0.5) / 64.0;\n"
    "    pr = max(pr, 0.045);\n"
    "    float a = pr * pr;\n"
    "    vec3 V = vec3(sqrt(1.0 - NoV * NoV), 0.0, NoV);\n"
    "    float A = 0.0, B = 0.0;\n"
    "    const uint NS = 1024u;\n"
    "    for (uint i = 0u; i < NS; i++) {\n"
    "        vec2 x = br_hammersley(i, NS);\n"
    "        float ph = 6.2831853 * x.x;\n"
    "        float ct = sqrt((1.0 - x.y) / (1.0 + (a * a - 1.0) * x.y)), st = sqrt(1.0 - ct * ct);\n"
    "        vec3 H = vec3(st * cos(ph), st * sin(ph), ct);\n"
    "        vec3 L = 2.0 * dot(V, H) * H - V;\n"
    "        float NoL = L.z, NoH = H.z, VoH = max(dot(V, H), 0.0);\n"
    "        if (NoL <= 0.0) continue;\n"
    "        float v = br_V_SmithGGXCorrelated(NoV, NoL, a) * 4.0 * NoL * VoH / NoH;\n"
    "        float fc = pow(1.0 - VoH, 5.0);\n"
    "        A += (1.0 - fc) * v;\n"
    "        B += fc * v;\n"
    "    }\n"
    "    return vec4(A / float(NS), B / float(NS), 0.0, 0.0);\n"
    "}\n"
    "\n"
    "void main()\n"
    "{\n"
    "#ifdef BR_ES\n"
    "    o_color = br_dfg(ivec2(gl_FragCoord.xy));\n"
    "#else\n"
    "    ivec2 g = ivec2(gl_GlobalInvocationID.xy);\n"
    "    if (g.x >= 64 || g.y >= 64) return;\n"
    "    imageStore(br_out, g, br_dfg(g));\n"
    "#endif\n"
    "}\n"
    "\n",
    0};
static char const *const br__glsl_env_comp[] = {
    "// The environment cube: mode 0 bakes level 0 from the procedural sky or\n"
    "// the equirectangular picture; mode 1 prefilters one level for its\n"
    "// roughness (GGX, importance sampled, reading lower-resolution levels of\n"
    "// the source for wide lobes: Karis' filtered importance sampling).\n"
    "#ifdef BR_ES\n"
    "// GLSL ES 3.00 has no compute shaders: a fragment shader drawn over one\n"
    "// face of one level at a time (u_face), into that face as the target.\n"
    "layout(location = 0) out vec4 o_color;\n"
    "uniform int u_face;\n"
    "#else\n"
    "layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;\n"
    "layout(rgba16f, binding = 0) uniform writeonly imageCube br_out;\n"
    "#endif\n"
    "layout(binding = 1) uniform samplerCube br_srccube;\n"
    "layout(binding = 2) uniform sampler2D br_equirect;\n"
    "uniform int u_mode;\n"
    "uniform int u_size;\n"
    "uniform float u_rough;\n"
    "uniform int u_image;\n"
    "uniform float u_rot;\n"
    "uniform float u_intensity;\n"
    "uniform float u_srcsize;\n"
    "\n"
    "vec3 br_dir(int face, vec2 uv)\n"
    "{\n"
    "    vec2 p = uv * 2.0 - 1.0;\n"
    "    if (face == 0) return normalize(vec3(1.0, -p.y, -p.x));\n"
    "    if (face == 1) return normalize(vec3(-1.0, -p.y, p.x));\n"
    "    if (face == 2) return normalize(vec3(p.x, 1.0, p.y));\n"
    "    if (face == 3) return normalize(vec3(p.x, -1.0, -p.y));\n"
    "    if (face == 4) return normalize(vec3(p.x, -p.y, 1.0));\n"
    "    return normalize(vec3(-p.x, -p.y, -1.0));\n"
    "}\n"
    "\n"
    "vec2 br_hammersley(uint i, uint n)\n"
    "{\n"
    "    uint b = i;\n"
    "    b = (b << 16u) | (b >> 16u);\n"
    "    b = ((b & 0x55555555u) << 1u) | ((b & 0xAAAAAAAAu) >> 1u);\n"
    "    b = ((b & 0x33333333u) << 2u) | ((b & 0xCCCCCCCCu) >> 2u);\n"
    "    b = ((b & 0x0F0F0F0Fu) << 4u) | ((b & 0xF0F0F0F0u) >> 4u);\n"
    "    b = ((b & 0x00FF00FFu) << 8u) | ((b & 0xFF00FF00u) >> 8u);\n"
    "    return vec2(float(i) / float(n), float(b) * 2.3283064365386963e-10);\n"
    "}\n"
    "\n"
    "// texel g.xy of face g.z\n"
    "vec4 br_bake(ivec3 g)\n"
    "{\n"
    "    vec3 N = br_dir(g.z, (vec2(g.xy) + 0.5) / float(u_size));\n"
    "    if (u_mode == 0) {\n"
    "        vec3 c;\n"
    "        if (u_image != 0) {\n"
    "            float cr = cos(u_rot), sr = sin(u_rot);\n"
    "            vec3 r = vec3(cr * N.x + sr * N.z, N.y, -sr * N.x + cr * N.z);\n"
    "            vec2 uv = vec2(0.5 + atan(r.x, -r.z) / 6.2831853, acos(clamp(r.y, -1.0, 1.0)) / 3.14159265);\n"
    "            // at the cube's density (a face spans a quarter of the width):\n"
    "            // a large picture is averaged, not point sampled\n"
    "            float lod = max(log2(float(textureSize(br_equirect, 0).x) / (4.0 * float(u_size))), 0.0);\n"
    "            c = textureLod(br_equirect, uv, lod).rgb * u_intensity;\n"
    "        } else {\n"
    "            c = br_sky_radiance(N, false);\n"
    "        }\n"
    "        return vec4(c, 1.0);\n"
    "    }\n"
    "    float a = u_rough * u_rough;\n"
    "    vec3 up = abs(N.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);\n"
    "    vec3 T = normalize(cross(up, N)), B = cross(N, T);\n"
    "    vec3 s = vec3(0.0);\n"
    "    float w = 0.0;\n"
    "    const uint NS = 128u;\n"
    "    for (uint i = 0u; i < NS; i++) {\n"
    "        vec2 x = br_hammersley(i, NS);\n"
    "        float ph = 6.2831853 * x.x;\n"
    "        float ct = sqrt((1.0 - x.y) / (1.0 + (a * a - 1.0) * x.y)), st = sqrt(1.0 - ct * ct);\n",
    "        vec3 H = T * (st * cos(ph)) + B * (st * sin(ph)) + N * ct;\n"
    "        vec3 L = 2.0 * dot(N, H) * H - N;\n"
    "        float NoL = dot(N, L);\n"
    "        if (NoL <= 0.0) continue;\n"
    "        float NoH = ct;\n"
    "        float D = br_D_GGX(NoH, a);\n"
    "        float pdf = D / 4.0 + 1e-6;   // NoH / (4 VoH) with V = N\n"
    "        float sa = 1.0 / (float(NS) * pdf), sp = 4.0 * 3.14159265 / (6.0 * u_srcsize * u_srcsize);\n"
    "        float lod = a == 0.0 ? 0.0 : max(0.5 * log2(sa / sp) + 1.0, 0.0);\n"
    "        s += textureLod(br_srccube, L, lod).rgb * NoL;\n"
    "        w += NoL;\n"
    "    }\n"
    "    return vec4(s / max(w, 1e-6), 1.0);\n"
    "}\n"
    "\n"
    "void main()\n"
    "{\n"
    "#ifdef BR_ES\n"
    "    o_color = br_bake(ivec3(ivec2(gl_FragCoord.xy), u_face));\n"
    "#else\n"
    "    ivec3 g = ivec3(gl_GlobalInvocationID);\n"
    "    if (g.x >= u_size || g.y >= u_size) return;\n"
    "    imageStore(br_out, g, br_bake(g));\n"
    "#endif\n"
    "}\n"
    "\n",
    0};
static char const *const br__glsl_fs_vert[] = {
    "// A triangle covering the target.\n"
    "out vec2 v_uv;\n"
    "void main()\n"
    "{\n"
    "    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
    "    v_uv = p;\n"
    "    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n"
    "\n",
    0};
static char const *const br__glsl_grid_frag[] = {
    "// An endless grid on y = 0 (see grid.vert): lines antialiased by their\n"
    "// screen-space width, fading with distance and grazing angle.\n"
    "in vec3 v_world;\n"
    "layout(location = 0) out vec4 o_color;\n"
    "\n"
    "float br_gridline(vec2 p, float step)\n"
    "{\n"
    "    vec2 g = p / step;\n"
    "    vec2 w = fwidth(g);\n"
    "    vec2 a = abs(fract(g - 0.5) - 0.5) / max(w, 1e-6);\n"
    "    return 1.0 - min(min(a.x, a.y), 1.0);\n"
    "}\n"
    "\n"
    "void main()\n"
    "{\n"
    "    vec3 w = v_world;\n"
    "    float step = u_grid.x;\n"
    "    float l1 = br_gridline(w.xz, step), l10 = br_gridline(w.xz, step * 10.0);\n"
    "    float dist = length(w - u_eye.xyz);\n"
    "    float fade = exp(-dist / (step * 120.0)) * smoothstep(0.0, 0.15, abs(normalize(w - u_eye.xyz).y));\n"
    "    float a = max(l1 * 0.55, l10) * fade * u_grid_color.a;\n"
    "    // the axes\n"
    "    vec2 ax = abs(w.xz) / max(fwidth(w.xz), 1e-6);\n"
    "    vec3 col = u_grid_color.rgb;\n"
    "    if (ax.y < 1.0) { col = vec3(0.65, 0.12, 0.1); a = max(a, (1.0 - ax.y) * fade); }\n"
    "    if (ax.x < 1.0) { col = vec3(0.1, 0.2, 0.7); a = max(a, (1.0 - ax.x) * fade); }\n"
    "    if (a <= 0.003) discard;\n"
    "    o_color = vec4(col * a, a);   // a display color; alpha is masked off\n"
    "}\n"
    "\n",
    0};
static char const *const br__glsl_grid_vert[] = {
    "// The ground grid: a square on y = 0 round the eye, snapped to the grid\n"
    "// step so lines stay put, wide enough that the lines have faded at its\n"
    "// edge. Real geometry, so depth testing is early and the sky is skipped.\n"
    "out vec3 v_world;\n"
    "void main()\n"
    "{\n"
    "    const vec2 c[6] = vec2[](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));\n"
    "    float R = u_grid.x * 700.0;\n"
    "    vec2 o = floor(u_eye.xz / u_grid.x) * u_grid.x;\n"
    "    vec2 p = o + c[gl_VertexID] * R;\n"
    "    v_world = vec3(p.x, 0.0, p.y);\n"
    "    gl_Position = u_vp * vec4(v_world, 1.0);\n"
    "}\n"
    "\n",
    0};
static char const *const br__glsl_line_frag[] = {
    "// Line meshes: unlit, fogged.\n"
    "in vec4 v_col;\n"
    "in vec3 v_world;\n"
    "flat in uint v_slot;\n"
    "layout(location = 0) out vec4 o_color;\n"
    "\n"
    "void main()\n"
    "{\n"
    "    vec3 c = v_col.rgb;\n"
    "    if (u_fog.w > 0.0) {\n"
    "        vec3 d = v_world - u_eye.xyz;\n"
    "        float f = 1.0 - exp(-u_fog.x * exp(-u_fog.z * (u_eye.y - u_fog.y)) * length(d));\n"
    "        c = mix(c, u_fog_color.rgb, clamp(f, 0.0, 1.0));\n"
    "    }\n"
    "    o_color = vec4(c, 0.0);   // a display color: not tone mapped\n"
    "}\n"
    "\n",
    0};
static char const *const br__glsl_line_vert[] = {
    "// Line meshes: each segment a quad width pixels wide, expanded here.\n"
    "// Six vertices a segment; gl_VertexID / 6 is the segment (the command's\n"
    "// first is the mesh's first index times 3), its two vertex indices read\n"
    "// from the index buffer, already absolute.\n"
    "#ifndef BR_ES\n"
    "layout(location = 5) in uint a_slot;\n"
    "#endif\n"
    "\n"
    "out vec4 v_col;\n"
    "out vec3 v_world;\n"
    "flat out uint v_slot;\n"
    "\n"
    "#ifdef BR_ES\n"
    "// GLSL ES 3.00: each index position's vertex (position, color) is a texel\n"
    "// of its own texture, written when the mesh is made.\n"
    "layout(binding = 18) uniform highp usampler2D br_linedata;\n"
    "vec3 br_lpos(uint k) { return uintBitsToFloat(br_texel(br_linedata, int(k)).xyz); }\n"
    "uint br_lrgba(uint k) { return br_texel(br_linedata, int(k)).w; }\n"
    "#else\n"
    "layout(std430, binding = 6) readonly buffer BrVerts { float br_vtx[]; };\n"
    "layout(std430, binding = 7) readonly buffer BrIdx { uint br_idx[]; };\n"
    "// k: a position in the index buffer\n"
    "vec3 br_lpos(uint k) { uint i = br_idx[k]; return vec3(br_vtx[i * 8u], br_vtx[i * 8u + 1u], br_vtx[i * 8u + 2u]); }\n"
    "uint br_lrgba(uint k) { return floatBitsToUint(br_vtx[br_idx[k] * 8u + 7u]); }\n"
    "#endif\n"
    "\n"
    "vec4 br_vcol(uint c)\n"
    "{\n"
    "    vec4 v = vec4(float(c & 255u), float((c >> 8) & 255u), float((c >> 16) & 255u), float(c >> 24)) / 255.0;\n"
    "    return vec4(br_srgb_to_linear(v.rgb), v.a);\n"
    "}\n"
    "\n"
    "void main()\n"
    "{\n"
    "#ifdef BR_ES\n"
    "    uint a_slot = br_slot_at(BR_ROOT + gl_InstanceID);\n"
    "#endif\n"
    "    uint seg = uint(gl_VertexID) / 6u, k = uint(gl_VertexID) % 6u;\n"
    "    uint ka = seg * 2u, kb = seg * 2u + 1u;\n"
    "    BrInst I = br_inst_at(a_slot);\n"
    "    BrMat M = br_mat_at(I.m.x);\n"
    "    vec4 pa = vec4(br_lpos(ka), 1.0), pb = vec4(br_lpos(kb), 1.0);\n"
    "    vec3 wa = vec3(dot(I.r0, pa), dot(I.r1, pa), dot(I.r2, pa));\n"
    "    vec3 wb = vec3(dot(I.r0, pb), dot(I.r1, pb), dot(I.r2, pb));\n"
    "    vec4 ca = u_vp * vec4(wa, 1.0), cb = u_vp * vec4(wb, 1.0);\n"
    "    // clip the segment to the near plane (reversed depth: z <= w)\n"
    "    if (ca.z > ca.w) ca = mix(ca, cb, (ca.z - ca.w) / ((ca.z - ca.w) - (cb.z - cb.w)));\n"
    "    if (cb.z > cb.w) cb = mix(cb, ca, (cb.z - cb.w) / ((cb.z - cb.w) - (ca.z - ca.w)));\n"
    "    vec2 sa = ca.xy / ca.w * u_viewport.xy, sb = cb.xy / cb.w * u_viewport.xy;\n"
    "    vec2 dir = sb - sa;\n"
    "    dir = dot(dir, dir) > 1e-8 ? normalize(dir) : vec2(1.0, 0.0);\n"
    "    vec2 nrm = vec2(-dir.y, dir.x) * M.misc.z;   // width / 2 in NDC*size/2 units\n"
    "    bool b = k == 1u || k == 2u || k == 4u;\n"
    "    float side = (k == 0u || k == 1u || k == 3u) ? -1.0 : 1.0;\n"
    "    vec4 c = b ? cb : ca;\n"
    "    c.xy += (nrm * side + (b ? dir : -dir) * M.misc.z * 0.5) / u_viewport.xy * c.w;\n"
    "    gl_Position = c;\n"
    "    v_col = br_vcol(b ? br_lrgba(kb) : br_lrgba(ka)) * M.color * br_unpack(I.m.z);\n"
    "    v_world = b ? wb : wa;\n"
    "    v_slot = a_slot;\n"
    "}\n"
    "\n",
    0};
static char const *const br__glsl_mesh_frag[] = {
    "// Surfaces: the material read, the app's surface code, lit by the sun\n"
    "// (shadowed), the clustered lights and the environment; fogged; written\n"
    "// tone mapped (direct) or as HDR. Variants by defines:\n"
    "//   BR_DEPTH_ONLY    shadow map and prepass: only alpha testing\n"
    "//   BR_OUTLINE_PASS  the outline mask: the node's outline group\n"
    "//   BR_MASK          alpha testing\n"
    "//   BR_PREVIEW       the first picture while the others compile: base\n"
    "//                    color, the sun unshadowed and the ambient light; no\n"
    "//                    material code; alpha testing and blending uniforms.\n"
    "//                    It compiles in a third of the time.\n"
    "// Blending is a uniform (u_blend), not a variant. Texture reads are each\n"
    "// written once, in loops whose counts are the material's: compilers inline\n"
    "// and unroll everything else, and a read written five times over three\n"
    "// sides and eight samplers made this shader take half a second to compile.\n"
    "in vec3 v_world;\n"
    "in vec3 v_nrm;\n"
    "in vec4 v_tan;\n"
    "in vec2 v_uv;\n"
    "in vec4 v_col;\n"
    "flat in uint v_slot;\n"
    "\n"
    "layout(location = 0) out vec4 o_color;\n"
    "\n"
    "layout(binding = 0) uniform sampler2DArrayShadow br_shadowmap;\n"
    "layout(binding = 1) uniform samplerCube br_envspec;\n"
    "layout(binding = 2) uniform sampler2D br_dfg;\n"
    "layout(binding = 3) uniform sampler2D br_aotex;\n"
    "layout(binding = 4) uniform sampler2DShadow br_spotmap;\n"
    "layout(binding = 8) uniform sampler2DArray br_ts0;\n"
    "layout(binding = 9) uniform sampler2DArray br_ts1;\n"
    "layout(binding = 10) uniform sampler2DArray br_ts2;\n"
    "layout(binding = 11) uniform sampler2DArray br_ts3;\n"
    "layout(binding = 12) uniform sampler2DArray br_tl0;\n"
    "layout(binding = 13) uniform sampler2DArray br_tl1;\n"
    "layout(binding = 14) uniform sampler2DArray br_tl2;\n"
    "layout(binding = 15) uniform sampler2DArray br_tl3;\n"
    "uniform int u_blend;   // premultiplied output for blending\n"
    "#ifdef BR_PREVIEW\n"
    "uniform int u_mask;    // alpha testing\n"
    "#endif\n"
    "\n"
    "struct br_surf {\n"
    "    vec3 world; vec3 normal; vec3 view; vec2 uv; vec4 color;\n"
    "    float metallic, roughness, occlusion; vec3 emissive; bool unlit;\n"
    "};\n"
    "vec4 br_params[2];\n"
    "uint br_slot;\n"
    "\n"
    "// For material code (see br_shader_make), the light as brayer's lighting\n"
    "// sees it: the direction toward the sun (unit; zero without one), the\n"
    "// sun's light (color times intensity; zero without one), how much of it\n"
    "// reaches a point (1 lit .. 0 in shadow; 1 in passes without lighting),\n"
    "// and the environment's diffuse light for a normal.\n"
    "vec3 br_sun_dir() { return u_sun_dir.w > 0.0 ? u_sun_dir.xyz : vec3(0.0); }\n"
    "vec3 br_sun_light() { return u_sun_dir.w > 0.0 ? u_sun_color.rgb : vec3(0.0); }\n"
    "float br_sun_shadow(vec3 world, vec3 normal);\n"
    "vec3 br_ambient(vec3 normal) { return br_sh(normal); }\n"
    "//@SURFACE\n"
    "\n"
    "// A texture from the arrays; gradients are taken by the caller, outside\n"
    "// any branch that differs between pixels.\n"
    "vec4 br_tex(uint ref, vec3 c, vec2 dx, vec2 dy)\n"
    "{\n"
    "    uint cls = (ref >> 16) & 3u;\n"
    "    c.z = float(ref & 0xffffu);\n"
    "    if ((ref & (1u << 20)) != 0u) {\n",
    "        if (cls == 0u) return textureGrad(br_ts0, c, dx, dy);\n"
    "        if (cls == 1u) return textureGrad(br_ts1, c, dx, dy);\n"
    "        if (cls == 2u) return textureGrad(br_ts2, c, dx, dy);\n"
    "        return textureGrad(br_ts3, c, dx, dy);\n"
    "    }\n"
    "    if (cls == 0u) return textureGrad(br_tl0, c, dx, dy);\n"
    "    if (cls == 1u) return textureGrad(br_tl1, c, dx, dy);\n"
    "    if (cls == 2u) return textureGrad(br_tl2, c, dx, dy);\n"
    "    return textureGrad(br_tl3, c, dx, dy);\n"
    "}\n"
    "\n"
    "// A material texture by uv, or by world position from three sides.\n"
    "struct br_uvs { vec2 uv, dx, dy; vec2 px, py, pz; vec2 dxx, dxy, dyx, dyy, dzx, dzy; vec3 w; bool tri; };\n"
    "\n"
    "br_uvs br_uv_setup(BrMat M, vec3 n)\n"
    "{\n"
    "    br_uvs u;\n"
    "    u.uv = v_uv;\n"
    "    u.dx = dFdx(v_uv);\n"
    "    u.dy = dFdy(v_uv);\n"
    "    u.tri = (floatBitsToUint(M.misc.w) & 8u) != 0u;\n"
    "    float k = 1.0 / max(M.misc.y, 1e-4);\n"
    "    vec3 p = v_world * k;\n"
    "    u.px = p.zy; u.py = p.xz; u.pz = p.xy;\n"
    "    vec3 dpx = dFdx(p), dpy = dFdy(p);\n"
    "    u.dxx = dpx.zy; u.dxy = dpy.zy; u.dyx = dpx.xz; u.dyy = dpy.xz; u.dzx = dpx.xy; u.dzy = dpy.xy;\n"
    "    vec3 w = abs(n);\n"
    "    w = w * w; w = w * w;\n"
    "    w /= w.x + w.y + w.z;\n"
    "    // sides that add under 2% are left out: a floor or a wall reads one\n"
    "    // projection, not three (derivatives are taken above, so the branches\n"
    "    // in br_mtex are safe)\n"
    "    w = max(w - 0.02, 0.0);\n"
    "    u.w = w / (w.x + w.y + w.z);\n"
    "    return u;\n"
    "}\n"
    "\n"
    "vec4 br_mtex(uint ref, br_uvs u)\n"
    "{\n"
    "    vec4 r = vec4(0.0);\n"
    "    for (int i = 0; i < (u.tri ? 3 : 1); i++) {\n"
    "        vec3 c; vec2 dx, dy; float w;\n"
    "        if (!u.tri) { c = vec3(u.uv, 0.0); dx = u.dx; dy = u.dy; w = 1.0; }\n"
    "        else if (i == 0) { c = vec3(u.px, 0.0); dx = u.dxx; dy = u.dxy; w = u.w.x; }\n"
    "        else if (i == 1) { c = vec3(u.py, 0.0); dx = u.dyx; dy = u.dyy; w = u.w.y; }\n"
    "        else { c = vec3(u.pz, 0.0); dx = u.dzx; dy = u.dzy; w = u.w.z; }\n"
    "        if (!u.tri) return br_tex(ref, c, dx, dy);\n"
    "        if (w > 0.0) r += br_tex(ref, c, dx, dy) * w;\n"
    "    }\n"
    "    return r;\n"
    "}\n"
    "\n"
    "#if !defined(BR_DEPTH_ONLY) && !defined(BR_OUTLINE_PASS) && !defined(BR_PREVIEW)\n"
    "\n"
    "// The sun's shadow: the cascade by view depth, the point pushed out along\n"
    "// the normal by a texel, a 5x5 tent filter in 9 bilinear compares\n"
    "// (Castano's filter, as in The Witness).\n"
    "float br_shadow_cascade(int c, vec3 p)\n"
    "{\n"
    "    vec4 s = u_shadow[c] * vec4(p, 1.0);\n"
    "    vec2 uv = s.xy * 0.5 + 0.5;\n"
    "    float z = s.z;\n"
    "    if (z >= 1.0) return 1.0;\n"
    "    float inv = u_shadowp.x, size = 1.0 / inv;\n"
    "    vec2 t = uv * size;\n"
    "    vec2 b = floor(t + 0.5);\n"
    "    float sx = t.x + 0.5 - b.x, sy = t.y + 0.5 - b.y;\n"
    "    b -= 0.5;\n"
    "    b *= inv;\n"
    "    float uw0 = 4.0 - 3.0 * sx, uw1 = 7.0, uw2 = 1.0 + 3.0 * sx;\n"
    "    float u0 = (3.0 - 2.0 * sx) / uw0 - 2.0, u1 = (3.0 + sx) / uw1, u2 = sx / uw2 + 2.0;\n"
    "    float vw0 = 4.0 - 3.0 * sy, vw1 = 7.0, vw2 = 1.0 + 3.0 * sy;\n"
    "    float w0 = (3.0 - 2.0 * sy) / vw0 - 2.0, w1 = (3.0 + sy) / vw1, w2 = sy / vw2 + 2.0;\n"
    "    float L = float(c), r = 0.0;\n",
    "    r += uw0 * vw0 * texture(br_shadowmap, vec4(b + vec2(u0, w0) * inv, L, z));\n"
    "    r += uw1 * vw0 * texture(br_shadowmap, vec4(b + vec2(u1, w0) * inv, L, z));\n"
    "    r += uw2 * vw0 * texture(br_shadowmap, vec4(b + vec2(u2, w0) * inv, L, z));\n"
    "    r += uw0 * vw1 * texture(br_shadowmap, vec4(b + vec2(u0, w1) * inv, L, z));\n"
    "    r += uw1 * vw1 * texture(br_shadowmap, vec4(b + vec2(u1, w1) * inv, L, z));\n"
    "    r += uw2 * vw1 * texture(br_shadowmap, vec4(b + vec2(u2, w1) * inv, L, z));\n"
    "    r += uw0 * vw2 * texture(br_shadowmap, vec4(b + vec2(u0, w2) * inv, L, z));\n"
    "    r += uw1 * vw2 * texture(br_shadowmap, vec4(b + vec2(u1, w2) * inv, L, z));\n"
    "    r += uw2 * vw2 * texture(br_shadowmap, vec4(b + vec2(u2, w2) * inv, L, z));\n"
    "    return r / 144.0;\n"
    "}\n"
    "\n"
    "float br_shadow(vec3 world, vec3 n, float NoL)\n"
    "{\n"
    "    if (u_sun_color.w == 0.0) return 1.0;\n"
    "    float vz = dot(world - u_eye.xyz, u_fwd.xyz);\n"
    "    int nc = int(u_shadowp.y);\n"
    "    if (vz > u_splits[nc - 1]) return 1.0;\n"
    "    int c = 0;\n"
    "    while (c < nc - 1 && vz > u_splits[c]) c++;\n"
    "    float k = u_texel[c] * u_shadowp.z * (1.0 + 2.0 * sqrt(max(1.0 - NoL * NoL, 0.0)));\n"
    "    // the last cascade fades out over its last tenth; the next cascade is\n"
    "    // blended in near a split (no seam): a second cascade read in the same\n"
    "    // loop (one call written, not two)\n"
    "    float end = u_splits[nc - 1];\n"
    "    float f = c == nc - 1 ? 0.0 : smoothstep(u_splits[c] * 0.9, u_splits[c], vz);\n"
    "    float s = 1.0, s1 = 1.0;\n"
    "    for (int i = 0; i < (f > 0.0 ? 2 : 1); i++) {\n"
    "        float r = br_shadow_cascade(c + i, world + n * (i == 0 ? k : k * u_texel[c + 1] / u_texel[c]));\n"
    "        if (i == 0) s = r; else s1 = r;\n"
    "    }\n"
    "    if (c == nc - 1) return mix(s, 1.0, smoothstep(end * 0.9, end, vz));\n"
    "    return f > 0.0 ? mix(s, s1, f) : s;\n"
    "}\n"
    "\n"
    "struct br_pbr { vec3 n, v, dc, f0; float a, NoV, ecomp; };\n"
    "\n"
    "vec3 br_direct(br_pbr P, vec3 l, vec3 radiance)\n"
    "{\n"
    "    float NoL = dot(P.n, l);\n"
    "    if (NoL <= 0.0) return vec3(0.0);\n"
    "    vec3 h = normalize(P.v + l);\n"
    "    float NoH = clamp(dot(P.n, h), 0.0, 1.0), LoH = clamp(dot(l, h), 0.0, 1.0);\n"
    "    float D = br_D_GGX(NoH, P.a), V = br_V_SmithGGXCorrelated(P.NoV, NoL, P.a);\n"
    "    vec3 F = br_F_Schlick(P.f0, LoH);\n"
    "    vec3 spec = D * V * F * P.ecomp;\n"
    "    return (P.dc / BR_PI + spec) * radiance * NoL;\n"
    "}\n"
    "\n"
    "vec3 br_shade(br_surf s, float ao_screen)\n"
    "{\n"
    "    br_pbr P;\n"
    "    P.n = s.normal;\n"
    "    P.v = s.view;\n"
    "    P.NoV = max(dot(P.n, P.v), 1e-4);\n"
    "    float pr = clamp(s.roughness, 0.045, 1.0);\n"
    "    P.a = pr * pr;\n"
    "    float refl = s.color.a;   // (reflectance travels in alpha here; see main)\n"
    "    P.dc = s.color.rgb * (1.0 - s.metallic);\n"
    "    P.f0 = mix(vec3(0.16 * refl * refl), s.color.rgb, s.metallic);\n"
    "    vec2 dfg = textureLod(br_dfg, vec2(P.NoV, pr), 0.0).rg;\n"
    "    P.ecomp = 1.0 + P.f0.g * (1.0 / max(dfg.x + dfg.y, 1e-4) - 1.0);\n"
    "    vec3 c = vec3(0.0);\n"
    "    // the sun\n"
    "    if (u_sun_dir.w > 0.0) {\n"
    "        vec3 l = u_sun_dir.xyz;\n"
    "        float NoL = dot(P.n, l);\n",
    "        if (NoL > 0.0) c += br_direct(P, l, u_sun_color.rgb * br_shadow(s.world, P.n, NoL));\n"
    "    }\n"
    "    // the cluster's lights\n"
    "    float vz = dot(s.world - u_eye.xyz, u_fwd.xyz);\n"
    "    ivec3 q;\n"
    "    q.x = clamp(int(gl_FragCoord.x / u_cluster2.y), 0, int(u_cluster.x) - 1);\n"
    "    q.y = clamp(int(gl_FragCoord.y / u_cluster2.z), 0, int(u_cluster.y) - 1);\n"
    "    q.z = clamp(int(log(max(vz, 1e-4)) * u_cluster.w + u_cluster2.w), 0, int(u_cluster.z) - 1);\n"
    "    uvec2 cl = br_cluster_at((q.z * int(u_cluster.y) + q.y) * int(u_cluster.x) + q.x);\n"
    "    for (uint i = 0u; i < cl.y; i++) {\n"
    "        BrLight L = br_light_at(br_lidx_at(cl.x + i));\n"
    "        vec3 d = L.pos.xyz - s.world;\n"
    "        float d2 = max(dot(d, d), 1e-4);\n"
    "        float f = d2 * L.pos.w;\n"
    "        float win = clamp(1.0 - f * f, 0.0, 1.0);\n"
    "        vec3 l = d * inversesqrt(d2);\n"
    "        float att = win * win / d2;\n"
    "        if (L.color.w > 1.5) {   // spot\n"
    "            float cd = dot(-l, L.dir.xyz);\n"
    "            float sa = clamp(cd * L.spot.x + L.spot.y, 0.0, 1.0);\n"
    "            att *= sa * sa;\n"
    "        }\n"
    "        if (att > 0.0 && L.shadow.w > 0.0) {\n"
    "            // the light's shadow tile in the atlas: a spot's one, or the\n"
    "            // cube face of a point light that faces this point; pushed out\n"
    "            // along the normal by about a texel here, 3x3 tent in 4 taps\n"
    "            int tile = int(L.shadow.x);\n"
    "            if (L.color.w < 1.5) {\n"
    "                vec3 a = abs(-d);\n"
    "                int f = a.x >= a.y && a.x >= a.z ? (d.x > 0.0 ? 1 : 0) : a.y >= a.z ? (d.y > 0.0 ? 3 : 2) : (d.z > 0.0 ? 5 : 4);\n"
    "                tile += f;\n"
    "            }\n"
    "            float k = sqrt(d2) * L.dir.w * (1.0 + 2.0 * sqrt(max(1.0 - dot(P.n, l) * dot(P.n, l), 0.0)));\n"
    "            vec4 sp = br_shadowmats[tile] * vec4(s.world + P.n * k, 1.0);\n"
    "            vec3 q3 = sp.xyz / sp.w;\n"
    "            vec2 uv = q3.xy * 0.5 + 0.5;\n"
    "            if (all(greaterThan(uv, vec2(0.0))) && all(lessThan(uv, vec2(1.0))) && q3.z < 1.0) {\n"
    "                vec2 t = (vec2(float(tile % 4), float(tile / 4)) + uv) * 0.25, o = vec2(0.5) * u_shadowp.w;\n"
    "                float sh = texture(br_spotmap, vec3(t + vec2(-o.x, -o.y), q3.z)) + texture(br_spotmap, vec3(t + vec2(o.x, -o.y), q3.z))\n"
    "                         + texture(br_spotmap, vec3(t + vec2(-o.x, o.y), q3.z)) + texture(br_spotmap, vec3(t + vec2(o.x, o.y), q3.z));\n"
    "                att *= sh * 0.25;\n"
    "            }\n"
    "        }\n"
    "        if (att > 0.0) c += br_direct(P, l, L.color.rgb * att);\n"
    "    }\n"
    "    // the environment\n"
    "    float ao = min(s.occlusion, ao_screen);\n"
    "    vec3 E = P.f0 * dfg.x + dfg.y;\n"
    "    vec3 r = reflect(-P.v, P.n);\n"
    "    vec3 spec = textureLod(br_envspec, r, pr * u_env.x).rgb;\n"
    "    float sao = clamp(pow(P.NoV + ao, exp2(-16.0 * P.a - 1.0)) - 1.0 + ao, 0.0, 1.0);\n"
    "    c += P.dc * br_sh(P.n) * ao + spec * E * P.ecomp * sao;\n"
    "    return c;\n"
    "}\n"
    "\n"
    "float br_sun_shadow(vec3 world, vec3 normal)\n"
    "{\n"
    "    float NoL = dot(normal, u_sun_dir.xyz);\n"
    "    return u_sun_dir.w > 0.0 && NoL > 0.0 ? br_shadow(world, normal, NoL) : 0.0;\n"
    "}\n"
    "\n",
    "vec3 br_apply_fog(vec3 c, vec3 world)\n"
    "{\n"
    "    if (u_fog.w == 0.0) return c;\n"
    "    vec3 d = world - u_eye.xyz;\n"
    "    float dist = length(d), dy = d.y, k = u_fog.z;\n"
    "    float base = u_fog.x * exp(-k * (u_eye.y - u_fog.y));\n"
    "    float t = abs(k * dy) > 1e-4 ? (1.0 - exp(-k * dy)) / (k * dy) : 1.0;\n"
    "    float f = 1.0 - exp(-base * t * dist);\n"
    "    vec3 fc = u_fog_color.rgb;\n"
    "    if (u_sun_dir.w > 0.0) fc += u_sun_color.rgb * 0.08 * pow(max(dot(d / dist, u_sun_dir.xyz), 0.0), 8.0);\n"
    "    return mix(c, fc, clamp(f, 0.0, 1.0));\n"
    "}\n"
    "#else\n"
    "float br_sun_shadow(vec3 world, vec3 normal) { return 1.0; }\n"
    "#endif\n"
    "\n"
    "#ifdef BR_PREVIEW\n"
    "void main()\n"
    "{\n"
    "    BrInst I = br_inst_at(v_slot);\n"
    "    BrMat M = br_mat_at(I.m.x);\n"
    "    vec3 n = normalize(v_nrm);\n"
    "    if (!gl_FrontFacing) n = -n;\n"
    "    vec4 base = M.color * v_col * br_unpack(I.m.z);\n"
    "    if (M.tex.x != 0u) base *= br_mtex(M.tex.x, br_uv_setup(M, n));\n"
    "    if (u_mask != 0 && base.a < M.emissive.w) discard;\n"
    "    vec3 c = base.rgb;\n"
    "    float lit = 0.0;\n"
    "    if ((floatBitsToUint(M.misc.w) & 1u) == 0u) {\n"
    "        vec3 dc = base.rgb * (1.0 - M.pbr.x);\n"
    "        float NoL = max(dot(n, u_sun_dir.xyz), 0.0);\n"
    "        // (reflections: the ambient light seen in the mirror direction)\n"
    "        vec3 f0 = mix(vec3(0.04), base.rgb, M.pbr.x), V = normalize(u_eye.xyz - v_world);\n"
    "        c = dc * br_sh(n) + f0 * br_sh(reflect(-V, n)) + (u_sun_dir.w > 0.0 ? dc / BR_PI * u_sun_color.rgb * NoL : vec3(0.0));\n"
    "        if (u_misc.y > 0.0) c = br_tonemap(c + M.emissive.rgb);\n"
    "        lit = 1.0;\n"
    "    } else\n"
    "        c += M.emissive.rgb;\n"
    "    o_color = u_blend != 0 ? vec4(c * base.a, base.a) : vec4(c, lit);\n"
    "}\n"
    "#else\n"
    "void main()\n"
    "{\n"
    "    BrInst I = br_inst_at(v_slot);\n"
    "    BrMat M = br_mat_at(I.m.x);\n"
    "    br_slot = v_slot;\n"
    "    br_params[0] = M.params[0];\n"
    "    br_params[1] = M.params[1];\n"
    "#ifdef BR_OUTLINE_PASS\n"
    "    o_color = vec4(float((I.m.y >> 4) & 3u) / 3.0, 0.0, 0.0, 1.0);\n"
    "    return;\n"
    "#else\n"
    "    uint mflags = floatBitsToUint(M.misc.w);\n"
    "    vec3 n = normalize(v_nrm);\n"
    "    if (!gl_FrontFacing) n = -n;\n"
    "    br_uvs U = br_uv_setup(M, n);\n"
    "    vec4 base = M.color * v_col * br_unpack(I.m.z);\n"
    "#ifdef BR_DEPTH_ONLY\n"
    "    if (M.tex.x != 0u) base *= br_mtex(M.tex.x, U);\n"
    "#else\n"
    "    // the material's textures (base, metal-rough, normal, occlusion,\n"
    "    // emission), up to the last one it has, through one br_mtex\n"
    "    vec4 T0 = vec4(1.0), T1 = vec4(1.0), T2 = vec4(1.0), T3 = vec4(1.0), T4 = vec4(1.0);\n"
    "    int nt = M.tex2.x != 0u ? 5 : M.tex.w != 0u ? 4 : M.tex.z != 0u ? 3 : M.tex.y != 0u ? 2 : M.tex.x != 0u ? 1 : 0;\n"
    "    for (int k = 0; k < nt; k++) {\n"
    "        uint ref = k == 0 ? M.tex.x : k == 1 ? M.tex.y : k == 2 ? M.tex.z : k == 3 ? M.tex.w : M.tex2.x;\n"
    "        if (ref == 0u) continue;\n"
    "        vec4 t = br_mtex(ref, U);\n"
    "        if (k == 0) T0 = t; else if (k == 1) T1 = t; else if (k == 2) T2 = t; else if (k == 3) T3 = t; else T4 = t;\n"
    "    }\n"
    "    base *= T0;\n"
    "#endif\n"
    "#if defined(BR_MASK) || defined(BR_DEPTH_ONLY)\n"
    "#ifdef BR_MASK\n"
    "    if (base.a < M.emissive.w) discard;\n"
    "#endif\n"
    "#endif\n"
    "#ifdef BR_DEPTH_ONLY\n",
    "#ifdef BR_SURFACE_HOOK\n"
    "    br_surf s0;\n"
    "    s0.world = v_world; s0.normal = n; s0.view = vec3(0.0, 0.0, 1.0); s0.uv = v_uv; s0.color = base;\n"
    "    s0.metallic = 0.0; s0.roughness = 1.0; s0.occlusion = 1.0; s0.emissive = vec3(0.0); s0.unlit = true;\n"
    "    br_surface(s0);\n"
    "#endif\n"
    "    o_color = vec4(0.0);\n"
    "#else\n"
    "    br_surf s;\n"
    "    s.world = v_world;\n"
    "    s.view = normalize(u_eye.xyz - v_world);\n"
    "    s.uv = v_uv;\n"
    "    s.metallic = M.pbr.x;\n"
    "    s.roughness = M.pbr.y;\n"
    "    s.occlusion = 1.0;\n"
    "    if (M.tex.y != 0u) {\n"
    "        vec4 mr = T1;\n"
    "        s.roughness *= mr.g;\n"
    "        s.metallic *= mr.b;\n"
    "    }\n"
    "    if (M.tex.z != 0u) {\n"
    "        vec3 tn = T2.xyz * 2.0 - 1.0;\n"
    "        tn.xy *= M.pbr.w;\n"
    "        vec3 t = v_tan.xyz - n * dot(n, v_tan.xyz);\n"
    "        if (dot(t, t) > 1e-12) {\n"
    "            t = normalize(t);\n"
    "            vec3 b = cross(n, t) * (v_tan.w < 0.0 ? -1.0 : 1.0);\n"
    "            n = normalize(t * tn.x + b * tn.y + n * max(tn.z, 1e-3));\n"
    "        }\n"
    "    }\n"
    "    if (M.tex.w != 0u) s.occlusion = 1.0 + M.misc.x * (T3.r - 1.0);\n"
    "    s.emissive = M.emissive.rgb;\n"
    "    if (M.tex2.x != 0u) s.emissive *= T4.rgb;\n"
    "    s.normal = n;\n"
    "    s.color = base;\n"
    "    s.unlit = (mflags & 1u) != 0u;\n"
    "#ifdef BR_SURFACE_HOOK\n"
    "    br_surface(s);\n"
    "#endif\n"
    "    // keep the normal facing the eye after maps and hooks\n"
    "    if (dot(s.normal, s.view) < 0.0) s.normal = normalize(s.normal - s.view * (dot(s.normal, s.view) * 1.01));\n"
    "    float alpha = s.color.a;\n"
    "    // Display colors (unlit) are shown exactly as given: in the HDR target\n"
    "    // alpha is the tone mapper's weight, 0 for them (see post.frag)\n"
    "    vec3 c;\n"
    "    float lit = 1.0;\n"
    "    if (s.unlit) {\n"
    "        c = s.color.rgb;\n"
    "        lit = 0.0;\n"
    "    } else {\n"
    "        float ao = 1.0;\n"
    "        if (u_misc.w > 0.0) {\n"
    "            float a = texture(br_aotex, gl_FragCoord.xy * u_viewport.zw).r;\n"
    "            ao = mix(1.0, a, u_env.w);\n"
    "        }\n"
    "        s.color.a = M.pbr.z;\n"
    "        c = br_shade(s, ao);\n"
    "    }\n"
    "    c += s.emissive;\n"
    "    c = br_apply_fog(c, s.world);\n"
    "    if (u_misc.y > 0.0 && lit > 0.0) c = br_tonemap(c);   // direct: straight to the output\n"
    "    o_color = u_blend != 0 ? vec4(c * alpha, alpha) : vec4(c, lit);\n"
    "#endif\n"
    "#endif\n"
    "}\n"
    "#endif\n"
    "\n",
    0};
static char const *const br__glsl_mesh_vert[] = {
    "// Meshes: every draw of a pipeline in one multi-draw; a_slot (per\n"
    "// instance, offset by each command's base instance) names the node.\n"
    "#ifdef BR_ES\n"
    "// GLSL ES 3.00: no vertex layout. Each vertex is two texels of\n"
    "// br_vertices (position, normal; tangent, uv, color), read by its index\n"
    "// (gl_VertexID; indices are absolute); the node slot from the draw's root.\n"
    "layout(binding = 19) uniform highp usampler2D br_vertices;\n"
    "vec3 a_pos;\n"
    "vec4 a_nrm, a_tan, a_col;\n"
    "vec2 a_uv;\n"
    "uint a_slot;\n"
    "vec4 br_snorm1010102(uint v)\n"
    "{\n"
    "    ivec4 c = ivec4(int(v << 22) >> 22, int(v << 12) >> 22, int(v << 2) >> 22, int(v) >> 30);\n"
    "    return max(vec4(c) / vec4(511.0, 511.0, 511.0, 1.0), -1.0);\n"
    "}\n"
    "void br_fetch()\n"
    "{\n"
    "    uvec4 t0 = br_texel(br_vertices, gl_VertexID * 2), t1 = br_texel(br_vertices, gl_VertexID * 2 + 1);\n"
    "    a_pos = uintBitsToFloat(t0.xyz);\n"
    "    a_nrm = br_snorm1010102(t0.w);\n"
    "    a_tan = br_snorm1010102(t1.x);\n"
    "    a_uv = uintBitsToFloat(t1.yz);\n"
    "    a_col = vec4(uvec4(t1.w, t1.w >> 8, t1.w >> 16, t1.w >> 24) & 255u) / 255.0;\n"
    "    a_slot = br_slot_at(BR_ROOT + gl_InstanceID);\n"
    "}\n"
    "#else\n"
    "layout(location = 0) in vec3 a_pos;\n"
    "layout(location = 1) in vec4 a_nrm;\n"
    "layout(location = 2) in vec4 a_tan;\n"
    "layout(location = 3) in vec2 a_uv;\n"
    "layout(location = 4) in vec4 a_col;\n"
    "layout(location = 5) in uint a_slot;\n"
    "#endif\n"
    "\n"
    "// identical depth from every program that draws these vertices (the\n"
    "// prepass and the main pass test depth for equality)\n"
    "invariant gl_Position;\n"
    "\n"
    "out vec3 v_world;\n"
    "out vec3 v_nrm;\n"
    "out vec4 v_tan;\n"
    "out vec2 v_uv;\n"
    "out vec4 v_col;\n"
    "flat out uint v_slot;\n"
    "\n"
    "#ifdef BR_SHADOW_PASS\n"
    "uniform mat4 u_lvp;\n"
    "#ifdef BR_ES\n"
    "uniform int u_pancake;   // no depth clamp: casters before the near plane flattened onto it\n"
    "#endif\n"
    "#endif\n"
    "\n"
    "struct br_vert { vec3 world; vec3 normal; vec2 uv; vec4 color; };\n"
    "vec4 br_params[2];\n"
    "uint br_slot;\n"
    "//@VERTEX\n"
    "\n"
    "void main()\n"
    "{\n"
    "#ifdef BR_ES\n"
    "    br_fetch();\n"
    "#endif\n"
    "    BrInst I = br_inst_at(a_slot);\n"
    "    BrMat M0 = br_mat_at(I.m.x);\n"
    "    br_slot = a_slot;\n"
    "    br_params[0] = M0.params[0];\n"
    "    br_params[1] = M0.params[1];\n"
    "    vec4 p = vec4(a_pos, 1.0);\n"
    "    vec3 w = vec3(dot(I.r0, p), dot(I.r1, p), dot(I.r2, p));\n"
    "    mat3 M = mat3(I.r0.x, I.r1.x, I.r2.x, I.r0.y, I.r1.y, I.r2.y, I.r0.z, I.r1.z, I.r2.z);\n"
    "    // cofactors: the inverse transpose times the determinant, right for\n"
    "    // any scale, sign fixed for mirrored transforms\n"
    "    mat3 C = mat3(cross(M[1], M[2]), cross(M[2], M[0]), cross(M[0], M[1]));\n"
    "    float det = dot(M[0], C[0]);\n"
    "    br_vert v;\n"
    "    v.world = w;\n"
    "    v.normal = C * a_nrm.xyz * (det < 0.0 ? -1.0 : 1.0);\n"
    "    v.uv = a_uv;\n"
    "    v.color = vec4(br_srgb_to_linear(a_col.rgb), a_col.a);\n"
    "#ifdef BR_VERTEX_HOOK\n"
    "    br_vertex(v);\n"
    "#endif\n"
    "    v_world = v.world;\n"
    "    v_nrm = v.normal;\n"
    "    v_tan = vec4(M * a_tan.xyz, a_tan.w * (det < 0.0 ? -1.0 : 1.0));\n"
    "    v_uv = v.uv;\n"
    "    v_col = v.color;\n"
    "    v_slot = a_slot;\n"
    "#ifdef BR_SHADOW_PASS\n"
    "    gl_Position = u_lvp * vec4(v.world, 1.0);\n"
    "#ifdef BR_ES\n"
    "    if (u_pancake != 0) gl_Position.z = max(gl_Position.z, 0.0);\n"
    "#endif\n"
    "#else\n",
    "    gl_Position = u_vp * vec4(v.world, 1.0);\n"
    "#endif\n"
    "}\n"
    "\n",
    0};
static char const *const br__glsl_post_frag[] = {
    "// The HDR picture to display colors: bloom mixed in, tone mapped,\n"
    "// outlines drawn round outlined nodes; written linear (the target\n"
    "// accumulates refinement frames, or is the sRGB output).\n"
    "in vec2 v_uv;\n"
    "layout(location = 0) out vec4 o_color;\n"
    "layout(binding = 4) uniform sampler2D br_hdr;\n"
    "layout(binding = 5) uniform sampler2D br_bloomtex;\n"
    "layout(binding = 6) uniform sampler2D br_mask;\n"
    "#ifndef BR_ES\n"
    "layout(binding = 7) uniform sampler2DMS br_ms;   // (GLES3: resolved before, into br_hdr)\n"
    "#endif\n"
    "uniform int u_samples;   // >1: read the multisampled picture, tone mapping each sample\n"
    "uniform int u_has_bloom;\n"
    "uniform int u_has_outline;\n"
    "uniform int u_direct;   // 1: straight to the sRGB output, dithered (not refining)\n"
    "\n"
    "void main()\n"
    "{\n"
    "    vec3 bl = u_has_bloom != 0 ? textureLod(br_bloomtex, v_uv, 0.0).rgb * u_bloom.y : vec3(0.0);\n"
    "    float bw = u_has_bloom != 0 ? u_bloom.x : 0.0;\n"
    "    // alpha: how much of the sample is lit (tone mapped) rather than a\n"
    "    // display color (unlit things, lines, the background), shown as given\n"
    "    vec3 c;\n"
    "    float lit = 0.0;\n"
    "#ifndef BR_ES\n"
    "    if (u_samples > 1) {\n"
    "        // the resolve after tone mapping: edges between bright and dark\n"
    "        // average as they will be seen, not as light\n"
    "        ivec2 t = ivec2(v_uv * vec2(textureSize(br_ms)));\n"
    "        c = vec3(0.0);\n"
    "        for (int i = 0; i < u_samples; i++) {\n"
    "            vec4 h = texelFetch(br_ms, t, i);\n"
    "            c += mix(h.rgb, br_tonemap(mix(h.rgb, bl, bw)), clamp(h.a, 0.0, 1.0));\n"
    "            lit += clamp(h.a, 0.0, 1.0);\n"
    "        }\n"
    "        c /= float(u_samples);\n"
    "        lit /= float(u_samples);\n"
    "    } else\n"
    "#endif\n"
    "    {\n"
    "        vec4 h = textureLod(br_hdr, v_uv, 0.0);\n"
    "        c = mix(h.rgb, br_tonemap(mix(h.rgb, bl, bw)), clamp(h.a, 0.0, 1.0));\n"
    "        lit = clamp(h.a, 0.0, 1.0);\n"
    "    }\n"
    "    // grading, on the lit part of the pixel: white balance, saturation,\n"
    "    // contrast about the middle of the display range, vignette (none of\n"
    "    // it, and no cost, when the view asks for none)\n"
    "    if (lit > 0.0 && u_grade.w != 0.0) {\n"
    "        vec3 g = c * u_gain.rgb;\n"
    "        float y = dot(g, vec3(0.2126, 0.7152, 0.0722));\n"
    "        g = max(mix(vec3(y), g, u_grade.x), 0.0);\n"
    "        vec3 e = br_linear_to_srgb(g);\n"
    "        e = clamp((e - 0.5) * u_grade.y + 0.5, 0.0, 1.0);\n"
    "        g = br_srgb_to_linear(e);\n"
    "        vec2 q = v_uv * 2.0 - 1.0;\n"
    "        g *= 1.0 - u_grade.z * smoothstep(0.35, 1.45, dot(q, q));\n"
    "        c = mix(c, g, lit);\n"
    "    }\n"
    "    if (u_has_outline != 0) {\n"
    "        vec2 px = u_viewport.zw;\n"
    "        float m0 = textureLod(br_mask, v_uv, 0.0).r;\n"
    "        float w = u_outline_p.x;\n"
    "        // the strongest group near this pixel that differs from it; four\n"
    "        // taps first decide whether there can be any (most pixels: none)\n"
    "        float best = 0.0, cov = 0.0;\n"
    "        const int N = 12;\n"
    "        float any4 = abs(textureLod(br_mask, v_uv + vec2(w, 0.0) * px, 0.0).r - m0) + abs(textureLod(br_mask, v_uv - vec2(w, 0.0) * px, 0.0).r - m0)\n",
    "                   + abs(textureLod(br_mask, v_uv + vec2(0.0, w) * px, 0.0).r - m0) + abs(textureLod(br_mask, v_uv - vec2(0.0, w) * px, 0.0).r - m0)\n"
    "                   + abs(textureLod(br_mask, v_uv + vec2(w, w) * 0.7 * px, 0.0).r - m0) + abs(textureLod(br_mask, v_uv - vec2(w, w) * 0.7 * px, 0.0).r - m0);\n"
    "        for (int i = 0; i < N && any4 > 0.0; i++) {\n"
    "            float a = float(i) * 6.2831853 / float(N);\n"
    "            vec2 o = vec2(cos(a), sin(a)) * w * px;\n"
    "            float m = textureLod(br_mask, v_uv + o, 0.0).r;\n"
    "            if (abs(m - m0) > 0.1) { best = max(best, max(m, m0)); cov += 1.0; }\n"
    "        }\n"
    "        if (best > 0.0) {\n"
    "            int g = clamp(int(best * 3.0 + 0.5), 1, 3) - 1;\n"
    "            vec4 oc = u_outline[g];\n"
    "            c = mix(c, oc.rgb, oc.a * clamp(cov / 3.0, 0.0, 1.0));\n"
    "        }\n"
    "        if (m0 > 0.1) {\n"
    "            int g = clamp(int(m0 * 3.0 + 0.5), 1, 3) - 1;\n"
    "            c = mix(c, u_outline[g].rgb, 0.08);\n"
    "        }\n"
    "    }\n"
    "    if (u_direct != 0) {\n"
    "        vec3 e = br_linear_to_srgb(c);\n"
    "        float n = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5;\n"
    "        c = br_srgb_to_linear(clamp(e + n / 255.0, 0.0, 1.0));\n"
    "    }\n"
    "    o_color = vec4(c, 1.0);\n"
    "}\n"
    "\n",
    0};
static char const *const br__glsl_sky_frag[] = {
    "// The environment as background, where nothing was drawn (depth 0).\n"
    "//\n"
    "// A picture environment is drawn from the picture itself, at its own\n"
    "// resolution: the cube that lights surfaces is small (128 a face, about 81\n"
    "// texels a radian), while a 1080p view at a 60 degree field sees about\n"
    "// 935 pixels a radian. Magnified, it is read bicubic (Catmull-Rom, five\n"
    "// bilinear taps, clamped to the taps so that the sun cannot ring);\n"
    "// minified, through its mips at the footprint's level.\n"
    "in vec2 v_uv;\n"
    "layout(location = 0) out vec4 o_color;\n"
    "layout(binding = 6) uniform sampler2D br_equirect;\n"
    "uniform int u_image;   // 1: the environment is a picture\n"
    "uniform float u_rot;\n"
    "uniform float u_intensity;\n"
    "\n"
    "vec3 br_bicubic(vec2 uv, vec2 size)\n"
    "{\n"
    "    vec2 sp = uv * size, tp = floor(sp - 0.5) + 0.5, f = sp - tp;\n"
    "    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));\n"
    "    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);\n"
    "    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));\n"
    "    vec2 w3 = f * f * (-0.5 + 0.5 * f);\n"
    "    vec2 w12 = w1 + w2;\n"
    "    vec2 t0 = (tp - 1.0) / size, t3 = (tp + 2.0) / size, t12 = (tp + w2 / w12) / size;\n"
    "    vec3 a = textureLod(br_equirect, vec2(t12.x, t0.y), 0.0).rgb;\n"
    "    vec3 b = textureLod(br_equirect, vec2(t0.x, t12.y), 0.0).rgb;\n"
    "    vec3 c = textureLod(br_equirect, t12, 0.0).rgb;\n"
    "    vec3 d = textureLod(br_equirect, vec2(t3.x, t12.y), 0.0).rgb;\n"
    "    vec3 e = textureLod(br_equirect, vec2(t12.x, t3.y), 0.0).rgb;\n"
    "    float wa = w12.x * w0.y, wb = w0.x * w12.y, wc = w12.x * w12.y, wd = w3.x * w12.y, we = w12.x * w3.y;\n"
    "    vec3 r = (a * wa + b * wb + c * wc + d * wd + e * we) / (wa + wb + wc + wd + we);\n"
    "    return clamp(r, min(min(a, b), min(min(c, d), e)), max(max(a, b), max(max(c, d), e)));\n"
    "}\n"
    "\n"
    "void main()\n"
    "{\n"
    "    // the direction from the projection and the camera's rotation only:\n"
    "    // never from points unprojected near the eye, whose difference loses\n"
    "    // its precision as the eye goes far from the origin (the sky broke up\n"
    "    // into facets on zooming out). Columns 2 of the projection carry the\n"
    "    // refinement jitter; an orthographic view looks straight ahead.\n"
    "    vec2 ndc = v_uv * 2.0 - 1.0;\n"
    "    vec3 dv = u_proj[3][3] != 0.0 ? vec3(0.0, 0.0, -1.0)\n"
    "                                 : vec3((ndc.x + u_proj[2][0]) / u_proj[0][0], (ndc.y + u_proj[2][1]) / u_proj[1][1], -1.0);\n"
    "    vec3 d = normalize(transpose(mat3(u_view)) * dv);\n"
    "    vec3 c;\n"
    "    if (u_image != 0) {\n"
    "        // brayer's equirect mapping, as the environment bake\n"
    "        float cr = cos(u_rot), sr = sin(u_rot);\n"
    "        vec3 r = vec3(cr * d.x + sr * d.z, d.y, -sr * d.x + cr * d.z);\n"
    "        vec2 uv = vec2(0.5 + atan(r.x, -r.z) / 6.2831853, acos(clamp(r.y, -1.0, 1.0)) / 3.14159265);\n"
    "        // the footprint, with u taken the short way round the seam\n"
    "        vec2 dx = dFdx(uv), dy = dFdy(uv);\n"
    "        dx.x -= round(dx.x);\n"
    "        dy.x -= round(dy.x);\n"
    "        vec2 size = vec2(textureSize(br_equirect, 0));\n"
    "        float texels = max(length(dx * size), length(dy * size));\n",
    "        c = texels < 1.0 ? br_bicubic(uv, size) : textureGrad(br_equirect, uv, dx, dy).rgb;\n"
    "        c = c * u_intensity + br_sky_radiance(d, true) - br_sky_radiance(d, false);\n"
    "    } else {\n"
    "        c = br_sky_radiance(d, true);\n"
    "    }\n"
    "    if (u_misc.y > 0.0) c = br_tonemap(c);\n"
    "    o_color = vec4(c, 1.0);\n"
    "}\n"
    "\n",
    0};
// END GLSL

#if defined(_WIN32) && !defined(_WIN64)
#  define BR__APIENTRY __stdcall
#else
#  define BR__APIENTRY
#endif

// The GL functions brayer calls: the ones both profiles use, those of
// OpenGL 4.5 alone, and those of the GLES3 profile alone (all of them
// OpenGL 4.5 functions too, so the profile runs on a desktop context).
// With BRAYER_WEB, the first and third lists are the wasm imports
// br_gl_<name> that web/brayer-webgl.js provides (docs/backend.md).
#define BR__GLFUNCS(X) \
    X(unsigned, GetError, (void)) \
    X(void, GetIntegerv, (unsigned, int *)) \
    X(void, Enable, (unsigned)) \
    X(void, Disable, (unsigned)) \
    X(void, Viewport, (int, int, int, int)) \
    X(void, Scissor, (int, int, int, int)) \
    X(void, DepthFunc, (unsigned)) \
    X(void, DepthMask, (unsigned char)) \
    X(void, ColorMask, (unsigned char, unsigned char, unsigned char, unsigned char)) \
    X(void, CullFace, (unsigned)) \
    X(void, BlendFunc, (unsigned, unsigned)) \
    X(void, BlendColor, (float, float, float, float)) \
    X(void, PolygonOffset, (float, float)) \
    X(void, ClipControl, (unsigned, unsigned)) \
    X(void, DrawArrays, (unsigned, int, int)) \
    X(void, CreateBuffers, (int, unsigned *)) \
    X(void, NamedBufferStorage, (unsigned, ptrdiff_t, void const *, unsigned)) \
    X(void, NamedBufferData, (unsigned, ptrdiff_t, void const *, unsigned)) \
    X(void, NamedBufferSubData, (unsigned, ptrdiff_t, ptrdiff_t, void const *)) \
    X(void, BindBufferBase, (unsigned, unsigned, unsigned)) \
    X(void, BindBuffer, (unsigned, unsigned)) \
    X(void, DeleteBuffers, (int, unsigned const *)) \
    X(void, CreateVertexArrays, (int, unsigned *)) \
    X(void, VertexArrayElementBuffer, (unsigned, unsigned)) \
    X(void, BindVertexArray, (unsigned)) \
    X(void, DeleteVertexArrays, (int, unsigned const *)) \
    X(void, CreateTextures, (unsigned, int, unsigned *)) \
    X(void, TextureStorage2D, (unsigned, int, unsigned, int, int)) \
    X(void, TextureStorage3D, (unsigned, int, unsigned, int, int, int)) \
    X(void, TextureSubImage2D, (unsigned, int, int, int, int, int, unsigned, unsigned, void const *)) \
    X(void, TextureSubImage3D, (unsigned, int, int, int, int, int, int, int, unsigned, unsigned, void const *)) \
    X(void, TextureParameteri, (unsigned, unsigned, int)) \
    X(void, TextureParameterf, (unsigned, unsigned, float)) \
    X(void, GenerateTextureMipmap, (unsigned)) \
    X(void, BindTextureUnit, (unsigned, unsigned)) \
    X(void, DeleteTextures, (int, unsigned const *)) \
    X(void, CopyImageSubData, (unsigned, unsigned, int, int, int, int, unsigned, unsigned, int, int, int, int, int, int, int)) \
    X(void, CreateFramebuffers, (int, unsigned *)) \
    X(void, NamedFramebufferTexture, (unsigned, unsigned, unsigned, int)) \
    X(void, NamedFramebufferTextureLayer, (unsigned, unsigned, unsigned, int, int)) \
    X(void, NamedFramebufferDrawBuffer, (unsigned, unsigned)) \
    X(void, BindFramebuffer, (unsigned, unsigned)) \
    X(void, BlitNamedFramebuffer, (unsigned, unsigned, int, int, int, int, int, int, int, int, unsigned, unsigned)) \
    X(void, ClearNamedFramebufferfv, (unsigned, unsigned, int, float const *)) \
    X(void, DeleteFramebuffers, (int, unsigned const *)) \
    X(unsigned, CreateShader, (unsigned)) \
    X(void, ShaderSource, (unsigned, int, char const *const *, int const *)) \
    X(void, CompileShader, (unsigned)) \
    X(void, GetShaderiv, (unsigned, unsigned, int *)) \
    X(void, GetShaderInfoLog, (unsigned, int, int *, char *)) \
    X(unsigned, CreateProgram, (void)) \
    X(void, AttachShader, (unsigned, unsigned)) \
    X(void, LinkProgram, (unsigned)) \
    X(void, GetProgramiv, (unsigned, unsigned, int *)) \
    X(void, GetProgramInfoLog, (unsigned, int, int *, char *)) \
    X(void, DeleteShader, (unsigned)) \
    X(void, DeleteProgram, (unsigned)) \
    X(void, UseProgram, (unsigned)) \
    X(int, GetUniformLocation, (unsigned, char const *)) \
    X(void, ProgramUniform1i, (unsigned, int, int)) \
    X(void, ProgramUniform1f, (unsigned, int, float)) \
    X(void, ProgramUniform2f, (unsigned, int, float, float)) \
    X(void, ProgramUniformMatrix4fv, (unsigned, int, int, unsigned char, float const *)) \
    X(void, Flush, (void)) \
    X(void, PixelStorei, (unsigned, int)) \
    X(void, ReadPixels, (int, int, int, int, unsigned, unsigned, void *)) \
    X(unsigned char, IsBuffer, (unsigned)) \
    X(void, GetNamedBufferParameteriv, (unsigned, unsigned, int *))
#define BR__GLFUNCS_GL(X) \
    X(unsigned char const *, GetString, (unsigned)) \
    X(void, MultiDrawElementsIndirect, (unsigned, unsigned, void const *, int, int)) \
    X(void, MultiDrawArraysIndirect, (unsigned, void const *, int, int)) \
    X(void, DispatchCompute, (unsigned, unsigned, unsigned)) \
    X(void, MemoryBarrier, (unsigned)) \
    X(void, TextureStorage2DMultisample, (unsigned, int, unsigned, int, int, unsigned char)) \
    X(void, GetTextureImage, (unsigned, int, unsigned, unsigned, int, void *)) \
    X(void, BindImageTexture, (unsigned, unsigned, int, unsigned char, int, unsigned, unsigned)) \
    X(unsigned, CheckNamedFramebufferStatus, (unsigned, unsigned)) \
    X(void, InvalidateNamedFramebufferData, (unsigned, int, unsigned const *)) \
    X(void, GenQueries, (int, unsigned *)) \
    X(void, DeleteQueries, (int, unsigned const *)) \
    X(void, QueryCounter, (unsigned, unsigned)) \
    X(void, GetQueryObjectiv, (unsigned, unsigned, int *)) \
    X(void, GetQueryObjectui64v, (unsigned, unsigned, uint64_t *)) \
    X(void, Finish, (void)) \
    X(void *, MapNamedBufferRange, (unsigned, ptrdiff_t, ptrdiff_t, unsigned)) \
    X(unsigned char, UnmapNamedBuffer, (unsigned)) \
    X(void, VertexArrayVertexBuffer, (unsigned, unsigned, unsigned, ptrdiff_t, int)) \
    X(void, VertexArrayAttribFormat, (unsigned, unsigned, int, unsigned, unsigned char, unsigned)) \
    X(void, VertexArrayAttribIFormat, (unsigned, unsigned, int, unsigned, unsigned)) \
    X(void, VertexArrayAttribBinding, (unsigned, unsigned, unsigned)) \
    X(void, EnableVertexArrayAttrib, (unsigned, unsigned)) \
    X(void, VertexArrayBindingDivisor, (unsigned, unsigned, unsigned)) \
    X(void *, FenceSync, (unsigned, unsigned)) \
    X(unsigned, ClientWaitSync, (void *, unsigned, uint64_t)) \
    X(void, DeleteSync, (void *))
#define BR__GLFUNCS_ES(X) \
    X(void, DrawElementsInstanced, (unsigned, int, unsigned, void const *, int)) \
    X(void, DrawArraysInstanced, (unsigned, int, int, int)) \
    X(void, CreateRenderbuffers, (int, unsigned *)) \
    X(void, NamedRenderbufferStorageMultisample, (unsigned, int, unsigned, int, int)) \
    X(void, NamedFramebufferRenderbuffer, (unsigned, unsigned, unsigned, unsigned)) \
    X(void, DeleteRenderbuffers, (int, unsigned const *)) \
    X(unsigned, GetUniformBlockIndex, (unsigned, char const *)) \
    X(void, UniformBlockBinding, (unsigned, unsigned, unsigned))
// The GLES3 profile's optional functions (null or failing when absent):
// WEBGL_multi_draw's (counts, offsets or firsts, instance counts: arrays
// of drawcount)
#define BR__GLFUNCS_ESOPT(X) \
    X(void, MultiDrawElementsInstanced, (unsigned, int const *, unsigned, void const *const *, int const *, int)) \
    X(void, MultiDrawArraysInstanced, (unsigned, int const *, int const *, int const *, int))

enum {
    BR__GL_DEPTH_TEST = 0x0B71, BR__GL_CULL_FACE = 0x0B44, BR__GL_BLEND = 0x0BE2, BR__GL_BACK = 0x0405,
    BR__GL_GREATER = 0x0204, BR__GL_EQUAL = 0x0202, BR__GL_GEQUAL = 0x0206, BR__GL_LEQUAL = 0x0203, BR__GL_LESS = 0x0201, BR__GL_ALWAYS = 0x0207,
    BR__GL_ONE = 1, BR__GL_ONE_MINUS_SRC_ALPHA = 0x0303, BR__GL_CONSTANT_ALPHA = 0x8003, BR__GL_ONE_MINUS_CONSTANT_ALPHA = 0x8004,
    BR__GL_POLYGON_OFFSET_FILL = 0x8037, BR__GL_DEPTH_CLAMP = 0x864F, BR__GL_FRAMEBUFFER_SRGB = 0x8DB9,
    BR__GL_TEXTURE_CUBE_MAP_SEAMLESS = 0x884F, BR__GL_LOWER_LEFT = 0x8CA1, BR__GL_ZERO_TO_ONE = 0x935F,
    BR__GL_NEGATIVE_ONE_TO_ONE = 0x935E, BR__GL_TRIANGLES = 4, BR__GL_UNSIGNED_INT = 0x1405,
    BR__GL_UNSIGNED_BYTE = 0x1401, BR__GL_FLOAT = 0x1406, BR__GL_INT_2_10_10_10_REV = 0x8D9F,
    BR__GL_UNIFORM_BUFFER = 0x8A11, BR__GL_SHADER_STORAGE_BUFFER = 0x90D2, BR__GL_DRAW_INDIRECT_BUFFER = 0x8F3F,
    BR__GL_DYNAMIC_STORAGE_BIT = 0x0100, BR__GL_STREAM_DRAW = 0x88E0, BR__GL_TEXTURE_2D = 0x0DE1,
    BR__GL_TEXTURE_2D_ARRAY = 0x8C1A, BR__GL_TEXTURE_CUBE_MAP = 0x8513, BR__GL_TEXTURE_2D_MULTISAMPLE = 0x9100,
    BR__GL_RGBA8 = 0x8058, BR__GL_SRGB8_ALPHA8 = 0x8C43, BR__GL_RGBA16F = 0x881A, BR__GL_RG16F = 0x822F,
    BR__GL_R8 = 0x8229, BR__GL_RGB16F = 0x881B, BR__GL_DEPTH_COMPONENT32F = 0x8CAC, BR__GL_RGBA = 0x1908,
    BR__GL_RGB = 0x1907, BR__GL_RED = 0x1903, BR__GL_DEPTH_COMPONENT = 0x1902, BR__GL_TEXTURE_MIN_FILTER = 0x2801,
    BR__GL_TEXTURE_MAG_FILTER = 0x2800, BR__GL_TEXTURE_WRAP_S = 0x2802, BR__GL_TEXTURE_WRAP_T = 0x2803,
    BR__GL_LINEAR = 0x2601, BR__GL_NEAREST = 0x2600, BR__GL_LINEAR_MIPMAP_LINEAR = 0x2703, BR__GL_CLAMP_TO_EDGE = 0x812F,
    BR__GL_REPEAT = 0x2901, BR__GL_TEXTURE_MAX_ANISOTROPY = 0x84FE, BR__GL_TEXTURE_COMPARE_MODE = 0x884C,
    BR__GL_TEXTURE_COMPARE_FUNC = 0x884D, BR__GL_COMPARE_REF_TO_TEXTURE = 0x884E, BR__GL_FRAMEBUFFER = 0x8D40,
    BR__GL_COLOR_ATTACHMENT0 = 0x8CE0, BR__GL_DEPTH_ATTACHMENT = 0x8D00, BR__GL_COLOR = 0x1800, BR__GL_DEPTH = 0x1801,
    BR__GL_FRAMEBUFFER_COMPLETE = 0x8CD5, BR__GL_COLOR_BUFFER_BIT = 0x4000, BR__GL_DEPTH_BUFFER_BIT = 0x0100,
    BR__GL_VERTEX_SHADER = 0x8B31, BR__GL_FRAGMENT_SHADER = 0x8B30, BR__GL_COMPUTE_SHADER = 0x91B9,
    BR__GL_COMPILE_STATUS = 0x8B81, BR__GL_LINK_STATUS = 0x8B82, BR__GL_ALL_BARRIER_BITS = (int)0xFFFFFFFF,
    BR__GL_WRITE_ONLY = 0x88B9, BR__GL_TIMESTAMP = 0x8E28, BR__GL_QUERY_RESULT = 0x8866,
    BR__GL_QUERY_RESULT_AVAILABLE = 0x8867, BR__GL_MAJOR_VERSION = 0x821B, BR__GL_MINOR_VERSION = 0x821C,
    BR__GL_RENDERER = 0x1F01, BR__GL_PACK_ALIGNMENT = 0x0D05, BR__GL_UNPACK_ALIGNMENT = 0x0CF5,
    BR__GL_PIXEL_PACK_BUFFER = 0x88EB, BR__GL_READ_FRAMEBUFFER = 0x8CA8, BR__GL_SYNC_GPU_COMMANDS_COMPLETE = 0x9117,
    BR__GL_ALREADY_SIGNALED = 0x911A, BR__GL_CONDITION_SATISFIED = 0x911C, BR__GL_MAP_READ_BIT = 0x0001,
    BR__GL_CLIENT_STORAGE_BIT = 0x0200, BR__GL_BUFFER_SIZE = 0x8764, BR__GL_PIXEL_UNPACK_BUFFER = 0x88EC,
    BR__GL_UNPACK_ROW_LENGTH = 0x0CF2, BR__GL_UNPACK_SKIP_ROWS = 0x0CF3, BR__GL_UNPACK_SKIP_PIXELS = 0x0CF4,
    BR__GL_UNPACK_SKIP_IMAGES = 0x806D, BR__GL_UNPACK_IMAGE_HEIGHT = 0x806E, BR__GL_PACK_ROW_LENGTH = 0x0D02,
    BR__GL_PACK_SKIP_ROWS = 0x0D03, BR__GL_PACK_SKIP_PIXELS = 0x0D04, BR__GL_PACK_SKIP_IMAGES = 0x806B,
    BR__GL_PACK_IMAGE_HEIGHT = 0x806C,
    BR__GL_TEXTURE_MAX_LEVEL = 0x813D, BR__GL_MAX_SAMPLES = 0x8D57, BR__GL_SCISSOR_TEST = 0x0C11,
    BR__GL_RGBA32UI = 0x8D70, BR__GL_COMPLETION_STATUS = 0x91B1, BR__GL_RENDERBUFFER = 0x8D41, BR__GL_RGBA_INTEGER = 0x8D99, BR__GL_STREAM_READ = 0x88E1, BR__GL_INVALID_INDEX = (int)0xFFFFFFFF,
};

// The GLES3 profile's data textures: RGBA32UI, this many texels a row
// (shaders/common.glsl's br_texel).
enum { BR__TW = 2048 };
enum { BR__CX = 16, BR__CY = 9, BR__CZ = 24 };   // light clusters

typedef struct {
#define X(r, n, a) r (BR__APIENTRY *n) a;
    BR__GLFUNCS(X)
    BR__GLFUNCS_GL(X)
    BR__GLFUNCS_ES(X)
    BR__GLFUNCS_ESOPT(X)
#undef X
} br__glf;

#ifdef BRAYER_WEB
// WebGL 2: the GL functions are the page's (web/brayer-webgl.js), wasm
// imports named br_gl_<Name>; the glproc finds them by name.
#define X(r, n, a) r br_gl_##n a;
BR__GLFUNCS(X)
BR__GLFUNCS_ES(X)
BR__GLFUNCS_ESOPT(X)
#undef X

static br_glfn br__webproc(void *ctx, char const *name)
{
    static struct { char const *name; br_glfn fn; } const t[] = {
#define X(r, n, a) {"gl" #n, (br_glfn)br_gl_##n},
        BR__GLFUNCS(X)
        BR__GLFUNCS_ES(X)
        BR__GLFUNCS_ESOPT(X)
#undef X
    };
    (void)ctx;
    for (iz i = 0; i < BR__COUNT(t); i++) {
        iz k = 0;
        while (t[i].name[k] && t[i].name[k] == name[k]) k++;
        if (t[i].name[k] == name[k]) return t[i].fn;
    }
    return 0;
}

br_glproc br_webgl(void) { return br__webproc; }
#endif

enum {
    BR__P_MESH, BR__P_DEPTH, BR__P_SHADOW, BR__P_OUTLINE, BR__P_LINE, BR__P_SKY, BR__P_GRID, BR__P_AO,
    BR__P_AOBLUR, BR__P_BLOOMDOWN, BR__P_BLOOMUP, BR__P_POST, BR__P_COPY, BR__P_ENV, BR__P_DFG, BR__P_PREVIEW,
};

// A program; pend: linked but not yet looked at (br_view_warm's, so the
// driver compiles them together; KHR_parallel_shader_compile: on threads
// of its own), its shaders and its GLES3 bindings [b0, b0 + nb) kept.
typedef struct { char name[40]; int32_t unit, block; } br__esbind;
typedef struct { uint64_t key; unsigned prog, vs, fs; int32_t pend, b0, nb; } br__progent;
enum { BR__NESB = 4096 };

// Per-frame lists, carved from the scratch arena.
typedef struct { int32_t first, count, pipe; } br__batch;
typedef struct {
    br__cmd   *cmds;
    uint32_t  *slots;
    br__batch *batches;
    int32_t    ncmds, nslots, nbatches, cap;
} br__lists;
typedef struct { int32_t b0, b1; } br__listrange;   // batches [b0, b1)

struct br__gl {
    br__glf  f;
    unsigned vao, vbo, ibo, inst, mats, ubo, stream_slots, stream_cmds, lights_buf, clusters_buf, lidx_buf, smats_buf;
    iz       cap_slots, cap_cmds, cap_lights, cap_clusters, cap_lidx;
    unsigned tarr[2][4];             // material texture arrays: linear, sRGB
    int32_t  tcap[2][4];
    unsigned sampler, dummy_arr, dummy_shadow, dummy_ao, dummy_2d, dummy_ms, dummy_spot;
    unsigned envsrc, envspec, envimg, dfg;
    int32_t  envimg_w, envimg_h;
    br__progent progs[256];
    int32_t  nprogs;
    br_arena scratch;                 // one fixed block, reset every frame
    int64_t  bytes;
    b32      dfg_done;
    unsigned sentinel;                // a buffer of a size no one else uses: is brayer's context current?
    b32      foreign;                 // another context was current at the last check (reported once)
    b32      stray;                   // GL errors were found left by other code (reported once per engine)
    // the GLES3 profile: storage buffers and vertices as textures, a
    // framebuffer for baking, the binding qualifiers taken out of the
    // program being built (set once it links), no clip control or depth
    // clamp (WebGL 2 without EXT_clip_control, EXT_depth_clamp)
    unsigned scene_tex, frame_tex, line_tex, vtx_tex, bake_fbo;
    int32_t  frame_rows, line_rows, mat_base;
    b32      noclip, noclamp;
    b32      multidraw;               // WEBGL_multi_draw: a call a batch, roots by gl_DrawID
    int32_t  cstatus;                 // COMPLETION_STATUS: 0 not yet asked, 1 known, -1 unknown to the driver
    b32      nowait;                  // a preview frame: programs still compiling are skipped
    br__esbind *esb;                  // BR__NESB, a pool for the programs pending (inactive #if branches count too)
    int32_t  nesb, npend;
    char    *scratch_base;            // the scratch block (kept through a lost context)
};

typedef struct br__vgl {
    int32_t  w, h, rw, rh, msaa, post, built;   // size, render size, samples, HDR path
    uint32_t feat;
    unsigned out_tex, out_fbo, out_depth;      // final (sRGB)
    unsigned ms_color, ms_depth, ms_fbo;       // main pass target
    unsigned hdr_tex, hdr_fbo;                 // resolved HDR (post path)
    unsigned pre_depth, pre_fbo;               // prepass
    unsigned ao_tex[2], ao_fbo[2];
    unsigned bloom_tex[6], bloom_fbo[6];
    int32_t  nbloom;
    unsigned acc_tex, acc_fbo;
    unsigned mask_tex, mask_fbo;
    unsigned shadow_tex, shadow_fbo[4];
    int32_t  shadow_n, shadow_c;
    br_m4    casc_vp[4];                       // as drawn
    uint64_t casc_hash[4];
    uint32_t casc_ver[4];
    b32      casc_valid[4];
    uint32_t casc_mat[4];                      // material version when drawn
    uint32_t casc_dver[4];                     // drawable list version when drawn
    int32_t  casc_rect[4][4];                  // texels the moving casters covered when drawn
    int32_t  casc_draw[4][4];                  // this frame's dirty texels (all: a full redraw)
    unsigned spot_tex, spot_fbo;               // spot shadow atlas, 4x4 tiles, made on first need
    int32_t  spot_light[16];                   // the light each tile was drawn for (0: none)
    br_m4    spot_vp[16];
    uint64_t spot_hash[16];
    uint32_t spot_ver[16], spot_dver[16], spot_mat[16];
    unsigned q[4][BR_NPASSES + 1];
    b32      qused[4];
    int64_t  frame;
    int64_t  bytes;
    unsigned rb_buf[2];                        // readback: buffers, fences, sizes, order begun
    void    *rb_sync[2];
    int32_t  rb_w[2], rb_h[2];
    int64_t  rb_seq[2], rb_next;
    b32      rb_want;                          // a copy asked for while both were in flight
} br__vgl;

// (WebGL: not asked. Each question is a round trip to the browser's GPU
// process, which answers only after everything before it, shader compiles
// included: a few per frame held the page's first picture back by
// seconds. brayer-webgl.js's debug option checks after every call.)
static void br__glcheck(br_engine *e, char const *where)
{
    if (BR__WEB) return;
    unsigned err = e->gl->f.GetError();
    if (err) {
        char msg[128];
        int n = 0;
        char const *p = "GL error after ";
        while (*p && n < 100) msg[n++] = *p++;
        for (p = where; *p && n < 120; ) msg[n++] = *p++;
        msg[n] = 0;
        br__diag(e, BR_D_GL, msg);
        while (e->gl->f.GetError()) {}
    }
}

// Whether the current GL context is brayer's (or shares its objects): the
// sentinel buffer is there, at its size. Two state queries, no GPU wait.
// Another context current on this thread (a toolkit's own) is reported
// once, naming the call, which then does no GL work at all.
#define BR__SENTINEL 7919
static b32 br__gl_here(br_engine *e, char const *what)
{
    br__gl *g = e->gl;
    br__glf *f = &g->f;
    int sz = 0;
    // (WebGL: the imports draw in one context, brayer's; asking would be
    // three round trips to the GPU process, see br__glcheck)
    if (BR__WEB) return 1;
    if (f->IsBuffer(g->sentinel)) f->GetNamedBufferParameteriv(g->sentinel, BR__GL_BUFFER_SIZE, &sz);
    if (sz == BR__SENTINEL) {
        g->foreign = 0;
        // errors other code left in brayer's context are cleared, so they are
        // not taken for brayer's own (reported after its calls), and said
        // once: another renderer has been drawing in this context
        unsigned err = f->GetError();
        if (err) {
            for (int i = 0; i < 32 && f->GetError(); i++) {}
            if (!g->stray) {
                static char const mid[] = ": GL errors were left in brayer's context by other code (first 0x";
                static char const tail[] = "), cleared. Another renderer drew in it: a toolkit whose idea of the current context went "
                                           "stale (after brayer's calls, have it make its own current again, e.g. "
                                           "SDL_GL_MakeCurrent(window, NULL))";
                char msg[64 + sizeof mid + 8 + sizeof tail];
                size_t n = strlen(what) < 63 ? strlen(what) : 63, k;
                memcpy(msg, what, n);
                memcpy(msg + n, mid, sizeof mid - 1);
                k = n + sizeof mid - 1;
                for (int d = 12; d >= 0; d -= 4) msg[k++] = "0123456789abcdef"[(err >> d) & 15];
                memcpy(msg + k, tail, sizeof tail);
                br__diag(e, BR_D_GL, msg);
            }
            g->stray = 1;
        }
        // the state brayer's uploads and reads depend on, which other code
        // in this context may have changed: whole rows, no skips, no pixel
        // buffers in the way of client memory
        static unsigned const zero[] = {BR__GL_UNPACK_ROW_LENGTH, BR__GL_UNPACK_SKIP_ROWS, BR__GL_UNPACK_SKIP_PIXELS,
                                        BR__GL_UNPACK_SKIP_IMAGES, BR__GL_UNPACK_IMAGE_HEIGHT, BR__GL_PACK_ROW_LENGTH,
                                        BR__GL_PACK_SKIP_ROWS, BR__GL_PACK_SKIP_PIXELS, BR__GL_PACK_SKIP_IMAGES, BR__GL_PACK_IMAGE_HEIGHT};
        // (GLES3 has no packing of images: the last two are OpenGL's)
        for (int i = 0; i < (int)BR__COUNT(zero) - (BR__ES ? 2 : 0); i++) f->PixelStorei(zero[i], 0);
        f->BindBuffer(BR__GL_PIXEL_UNPACK_BUFFER, 0);
        f->BindBuffer(BR__GL_PIXEL_PACK_BUFFER, 0);
        if (!BR__ES) f->Enable(BR__GL_TEXTURE_CUBE_MAP_SEAMLESS);
        return 1;
    }
    if (!g->foreign) {
        static char const tail[] = ": the current GL context is not brayer's (another made current on this thread?); "
                                   "nothing done: make brayer's current again (br_hostgl_current, hosted)";
        char msg[64 + sizeof tail];
        size_t n = strlen(what) < 63 ? strlen(what) : 63;
        memcpy(msg, what, n);
        memcpy(msg + n, tail, sizeof tail);
        br__diag(e, BR_D_GL, msg);
    }
    g->foreign = 1;
    return 0;
}

// GLES3: a data texture of rows x BR__TW texels (RGBA32UI, read by
// texelFetch), and texels [first, first + n) of one written from data (16
// bytes a texel): a part row, whole rows, a part row.
static unsigned br__es_dtex(br__glf *f, int32_t rows)
{
    unsigned t;
    f->CreateTextures(BR__GL_TEXTURE_2D, 1, &t);
    f->TextureStorage2D(t, 1, BR__GL_RGBA32UI, BR__TW, BR__MAX(rows, 1));
    f->TextureParameteri(t, BR__GL_TEXTURE_MIN_FILTER, BR__GL_NEAREST);
    f->TextureParameteri(t, BR__GL_TEXTURE_MAG_FILTER, BR__GL_NEAREST);
    return t;
}

static void br__es_put(br__glf *f, unsigned tex, int32_t first, int32_t n, void const *data)
{
    char const *p = (char const *)data;
    f->PixelStorei(BR__GL_UNPACK_ALIGNMENT, 4);
    while (n > 0) {
        int32_t x = first % BR__TW, y = first / BR__TW, k;
        if (x == 0 && n >= BR__TW) {
            k = n / BR__TW * BR__TW;
            f->TextureSubImage2D(tex, 0, 0, y, BR__TW, k / BR__TW, BR__GL_RGBA_INTEGER, BR__GL_UNSIGNED_INT, p);
        } else {
            k = BR__MIN(n, BR__TW - x);
            f->TextureSubImage2D(tex, 0, x, y, k, 1, BR__GL_RGBA_INTEGER, BR__GL_UNSIGNED_INT, p);
        }
        first += k;
        n -= k;
        p += (iz)k * 16;
    }
}

static b32 br__gl_init(br_engine *e)
{
    // after a lost context, the old struct and its scratch block, made anew
    br__gl *g = e->gl_lost;
    char *mem = 0;
    if (g) {
        mem = g->scratch_base;
        br__esbind *esb = g->esb;
        memset(g, 0, sizeof *g);
        g->scratch_base = mem;
        g->esb = esb;
    } else {
        g = BR__NEW(e->arena, br__gl, 1);
    }
    if (!g) return 0;
#define X(r, n, a) g->f.n = (r (BR__APIENTRY *) a)e->host.glproc(e->host.ctx, "gl" #n); \
    if (!g->f.n) { br__diag(e, BR_D_GL, "missing GL function gl" #n); return 0; }
    BR__GLFUNCS(X)
    if (BR__ES) { BR__GLFUNCS_ES(X) }
    else { BR__GLFUNCS_GL(X) }
#undef X
    br__glf *f = &g->f;
    int maj = 0, min = 0;
    f->GetIntegerv(BR__GL_MAJOR_VERSION, &maj);
    f->GetIntegerv(BR__GL_MINOR_VERSION, &min);
    if (maj * 10 + min < (BR__ES ? 30 : 45)) return 0;
    e->gl = g;
    if (BR__ES) {   // clip control (EXT_clip_control) or depth remapped in the vertex shaders
        while (f->GetError()) {}
        f->ClipControl(BR__GL_LOWER_LEFT, BR__GL_ZERO_TO_ONE);
        if (f->GetError()) g->noclip = 1;
        else f->ClipControl(BR__GL_LOWER_LEFT, BR__GL_NEGATIVE_ONE_TO_ONE);
        while (f->GetError()) {}
        f->Enable(BR__GL_DEPTH_CLAMP);   // EXT_depth_clamp, or shadow casters flattened in the shader
        if (f->GetError()) g->noclamp = 1;
        f->Disable(BR__GL_DEPTH_CLAMP);
        while (f->GetError()) {}
#ifdef BRAYER_GLES3_NOCLIP
        g->noclip = g->noclamp = 1;   // (to test the fallbacks on a desktop context: WebGL 2 alone)
#endif
#ifdef BRAYER_WEB
        // WEBGL_multi_draw, when the page has it (an empty call taken).
        // (Not asked on a desktop context, whose loaders return stubs for
        // any name and whose GLSL ES has no gl_DrawID.)
#define X(r, n, a) g->f.n = (r (BR__APIENTRY *) a)e->host.glproc(e->host.ctx, "gl" #n);
        BR__GLFUNCS_ESOPT(X)
#undef X
        if (f->MultiDrawElementsInstanced && f->MultiDrawArraysInstanced) {
            int one = 1;
            void const *zero = 0;
            f->MultiDrawElementsInstanced(BR__GL_TRIANGLES, &one, BR__GL_UNSIGNED_INT, &zero, &one, 0);
            g->multidraw = !f->GetError();
            while (f->GetError()) {}
        }
#endif
    }
    f->CreateBuffers(1, &g->sentinel);
    f->NamedBufferStorage(g->sentinel, BR__SENTINEL, 0, 0);
    // the scratch block: lists for every pass of a frame
    iz sb = (iz)e->d.max_nodes * 400 + (4 << 20);
    if (!mem) mem = (char *)br_alloc(e->arena, sb, 64);
    g->scratch_base = mem;
    if (BR__ES && !g->esb) g->esb = BR__NEW(e->arena, br__esbind, BR__NESB);
    if (!mem || (BR__ES && !g->esb)) {
        e->gl = 0;
        br__diag(e, BR_D_OOM, "br_new: no room for the frame scratch");
        return 0;
    }
    g->scratch.beg = mem;
    g->scratch.end = mem + sb;
    // geometry, instances, materials, frame values
    if (!BR__ES) {
        f->CreateBuffers(1, &g->vbo);
        f->NamedBufferStorage(g->vbo, (ptrdiff_t)e->d.vertex_bytes, 0, BR__GL_DYNAMIC_STORAGE_BIT);
    }
    // (the index buffer is the vertex array's before it has storage:
    // WebGL fixes a buffer's kind at its first binding)
    f->CreateBuffers(1, &g->ibo);
    f->CreateVertexArrays(1, &g->vao);
    f->VertexArrayElementBuffer(g->vao, g->ibo);
    f->NamedBufferStorage(g->ibo, (ptrdiff_t)e->d.index_bytes, 0, BR__GL_DYNAMIC_STORAGE_BIT);
    if (BR__ES) {
        // instances, then materials, in one texture (whole rows each)
        int32_t ri = (e->d.max_nodes * 4 + BR__TW - 1) / BR__TW, rm = (e->d.max_materials * 8 + BR__TW - 1) / BR__TW;
        g->scene_tex = br__es_dtex(f, ri + rm);
        g->mat_base = ri * BR__TW;
        g->frame_rows = (BR__CX * BR__CY * BR__CZ / 2 + 64 * 5 + 1024 + BR__TW - 1) / BR__TW;
        g->frame_tex = br__es_dtex(f, g->frame_rows);
        // the vertices: two texels each, read by index (no vertex layout)
        g->vtx_tex = br__es_dtex(f, (int32_t)((e->d.vertex_bytes / 16 + BR__TW - 1) / BR__TW));
        f->CreateFramebuffers(1, &g->bake_fbo);
    } else {
        f->CreateBuffers(1, &g->inst);
        f->NamedBufferStorage(g->inst, (ptrdiff_t)e->d.max_nodes * 64, 0, BR__GL_DYNAMIC_STORAGE_BIT);
        f->CreateBuffers(1, &g->mats);
        f->NamedBufferStorage(g->mats, (ptrdiff_t)e->d.max_materials * (ptrdiff_t)sizeof(br__gmat), 0, BR__GL_DYNAMIC_STORAGE_BIT);
        f->CreateBuffers(1, &g->stream_cmds);
        f->CreateBuffers(1, &g->lights_buf);
        f->CreateBuffers(1, &g->clusters_buf);
        f->CreateBuffers(1, &g->lidx_buf);
    }
    f->CreateBuffers(1, &g->ubo);
    if (!BR__ES) f->CreateBuffers(1, &g->stream_slots);
    f->CreateBuffers(1, &g->smats_buf);
    f->NamedBufferStorage(g->smats_buf, 16 * 64, 0, BR__GL_DYNAMIC_STORAGE_BIT);
    g->bytes = e->d.vertex_bytes + e->d.index_bytes + (int64_t)e->d.max_nodes * 64 + (int64_t)e->d.max_materials * (int64_t)sizeof(br__gmat);
    if (!BR__ES) {   // the vertex layout (br__vtx) and the per-instance node slot (GLES3: read from textures)
        f->VertexArrayVertexBuffer(g->vao, 0, g->vbo, 0, 32);
        f->VertexArrayAttribFormat(g->vao, 0, 3, BR__GL_FLOAT, 0, 0);
        f->VertexArrayAttribFormat(g->vao, 1, 4, BR__GL_INT_2_10_10_10_REV, 1, 12);
        f->VertexArrayAttribFormat(g->vao, 2, 4, BR__GL_INT_2_10_10_10_REV, 1, 16);
        f->VertexArrayAttribFormat(g->vao, 3, 2, BR__GL_FLOAT, 0, 20);
        f->VertexArrayAttribFormat(g->vao, 4, 4, BR__GL_UNSIGNED_BYTE, 1, 28);
        for (unsigned a = 0; a < 5; a++) {
            f->VertexArrayAttribBinding(g->vao, a, 0);
            f->EnableVertexArrayAttrib(g->vao, a);
        }
        f->VertexArrayAttribIFormat(g->vao, 5, 1, BR__GL_UNSIGNED_INT, 0);
        f->VertexArrayAttribBinding(g->vao, 5, 1);
        f->EnableVertexArrayAttrib(g->vao, 5);
        f->VertexArrayBindingDivisor(g->vao, 1, 1);
    }
    // material textures: repeat, trilinear, anisotropic
    // dummies so every sampler always has a texture of its kind
    uint8_t white[4] = {255, 255, 255, 255};
    f->CreateTextures(BR__GL_TEXTURE_2D_ARRAY, 1, &g->dummy_arr);
    f->TextureStorage3D(g->dummy_arr, 1, BR__GL_RGBA8, 1, 1, 1);
    f->TextureSubImage3D(g->dummy_arr, 0, 0, 0, 0, 1, 1, 1, BR__GL_RGBA, BR__GL_UNSIGNED_BYTE, white);
    f->CreateTextures(BR__GL_TEXTURE_2D_ARRAY, 1, &g->dummy_shadow);
    f->TextureStorage3D(g->dummy_shadow, 1, BR__GL_DEPTH_COMPONENT32F, 1, 1, 1);
    float one = 1;
    f->TextureSubImage3D(g->dummy_shadow, 0, 0, 0, 0, 1, 1, 1, BR__GL_DEPTH_COMPONENT, BR__GL_FLOAT, &one);
    f->TextureParameteri(g->dummy_shadow, BR__GL_TEXTURE_COMPARE_MODE, BR__GL_COMPARE_REF_TO_TEXTURE);
    f->TextureParameteri(g->dummy_shadow, BR__GL_TEXTURE_COMPARE_FUNC, BR__GL_LEQUAL);
    f->CreateTextures(BR__GL_TEXTURE_2D, 1, &g->dummy_ao);
    f->TextureStorage2D(g->dummy_ao, 1, BR__GL_RGBA8, 1, 1);
    f->TextureSubImage2D(g->dummy_ao, 0, 0, 0, 1, 1, BR__GL_RGBA, BR__GL_UNSIGNED_BYTE, white);
    f->CreateTextures(BR__GL_TEXTURE_2D, 1, &g->dummy_spot);
    f->TextureStorage2D(g->dummy_spot, 1, BR__GL_DEPTH_COMPONENT32F, 1, 1);
    f->TextureSubImage2D(g->dummy_spot, 0, 0, 0, 1, 1, BR__GL_DEPTH_COMPONENT, BR__GL_FLOAT, &one);
    f->TextureParameteri(g->dummy_spot, BR__GL_TEXTURE_COMPARE_MODE, BR__GL_COMPARE_REF_TO_TEXTURE);
    f->TextureParameteri(g->dummy_spot, BR__GL_TEXTURE_COMPARE_FUNC, BR__GL_LEQUAL);
    if (!BR__ES) {   // (GLES3: cube maps are seamless, and nothing samples a multisampled picture)
        f->CreateTextures(BR__GL_TEXTURE_2D_MULTISAMPLE, 1, &g->dummy_ms);
        f->TextureStorage2DMultisample(g->dummy_ms, 2, BR__GL_RGBA8, 1, 1, 1);
        f->Enable(BR__GL_TEXTURE_CUBE_MAP_SEAMLESS);
    }
    // the environment cubes and the DFG table
    f->CreateTextures(BR__GL_TEXTURE_CUBE_MAP, 1, &g->envsrc);
    f->TextureStorage2D(g->envsrc, 8, BR__GL_RGBA16F, 128, 128);
    f->TextureParameteri(g->envsrc, BR__GL_TEXTURE_MIN_FILTER, BR__GL_LINEAR_MIPMAP_LINEAR);
    f->TextureParameteri(g->envsrc, BR__GL_TEXTURE_MAG_FILTER, BR__GL_LINEAR);
    f->CreateTextures(BR__GL_TEXTURE_CUBE_MAP, 1, &g->envspec);
    f->TextureStorage2D(g->envspec, 6, BR__GL_RGBA16F, 128, 128);
    f->TextureParameteri(g->envspec, BR__GL_TEXTURE_MIN_FILTER, BR__GL_LINEAR_MIPMAP_LINEAR);
    f->TextureParameteri(g->envspec, BR__GL_TEXTURE_MAG_FILTER, BR__GL_LINEAR);
    f->CreateTextures(BR__GL_TEXTURE_2D, 1, &g->dfg);
    f->TextureStorage2D(g->dfg, 1, BR__GL_RG16F, 64, 64);
    f->TextureParameteri(g->dfg, BR__GL_TEXTURE_MIN_FILTER, BR__GL_LINEAR);
    f->TextureParameteri(g->dfg, BR__GL_TEXTURE_MAG_FILTER, BR__GL_LINEAR);
    f->TextureParameteri(g->dfg, BR__GL_TEXTURE_WRAP_S, BR__GL_CLAMP_TO_EDGE);
    f->TextureParameteri(g->dfg, BR__GL_TEXTURE_WRAP_T, BR__GL_CLAMP_TO_EDGE);
    g->bytes += 2 * 6 * 128 * 128 * 8 * 4 / 3 + 64 * 64 * 4;
    br__glcheck(e, "init");
    e->mats_dirty = 1;
    e->env_dirty = 1;
    return 1;
}

static void br__gl_free(br_engine *e)
{
    br__gl *g = e->gl;
    if (!g) return;
    if (!br__gl_here(e, "br_free")) { e->gl = 0; return; }   // never delete another context's objects
    br__glf *f = &g->f;
    f->DeleteBuffers(1, &g->sentinel);
    unsigned bufs[] = {g->vbo, g->ibo, g->inst, g->mats, g->ubo, g->stream_slots, g->stream_cmds, g->lights_buf, g->clusters_buf, g->lidx_buf, g->smats_buf};
    f->DeleteBuffers((int)BR__COUNT(bufs), bufs);
    f->DeleteVertexArrays(1, &g->vao);
    for (int s = 0; s < 2; s++) f->DeleteTextures(4, g->tarr[s]);
    unsigned tex[] = {g->dummy_arr, g->dummy_shadow, g->dummy_ao, g->dummy_ms, g->dummy_spot, g->envsrc, g->envspec, g->envimg, g->dfg,
                      g->scene_tex, g->frame_tex, g->line_tex, g->vtx_tex};
    f->DeleteTextures((int)BR__COUNT(tex), tex);
    if (g->bake_fbo) f->DeleteFramebuffers(1, &g->bake_fbo);
    for (int32_t i = 0; i < g->nprogs; i++) {
        if (g->progs[i].vs) f->DeleteShader(g->progs[i].vs);
        if (g->progs[i].fs) f->DeleteShader(g->progs[i].fs);
        if (g->progs[i].prog) f->DeleteProgram(g->progs[i].prog);
    }
    e->gl = 0;
}

static void br__finish(br_engine *, br__progent *);

// A dropped custom shader's programs (keyed by its slot) are deleted, so a
// new shader in the slot is compiled afresh.
static void br__gl_forget_shader(br_engine *e, int32_t slot)
{
    br__gl *g = e->gl;
    for (int32_t i = 0; i < g->nprogs;) {
        uint64_t k = g->progs[i].key;
        int32_t pipe = (int32_t)(k >> 8), kind = (int32_t)(k & 255);
        b32 mesh = kind == BR__P_MESH || kind == BR__P_DEPTH || kind == BR__P_SHADOW || kind == BR__P_OUTLINE;
        if (mesh && ((pipe >> 2) & 31) == slot) {
            br__finish(e, &g->progs[i]);
            if (g->progs[i].prog) g->f.DeleteProgram(g->progs[i].prog);
            g->progs[i] = g->progs[--g->nprogs];
        } else {
            i++;
        }
    }
}

static void br__gl_mesh(br_engine *e, br__vtx const *v, int32_t vfirst, int32_t nv, uint32_t const *idx, int32_t ifirst, int32_t ni,
                        b32 lines)
{
    br__gl *g = e->gl;
    br__glf *f = &g->f;
    if (BR__ES) br__es_put(f, g->vtx_tex, vfirst * 2, nv * 2, v);
    else f->NamedBufferSubData(g->vbo, (ptrdiff_t)vfirst * 32, (ptrdiff_t)nv * 32, v);
    f->NamedBufferSubData(g->ibo, (ptrdiff_t)ifirst * 4, (ptrdiff_t)ni * 4, idx);
    if (!BR__ES || !lines || ni <= 0) return;
    // GLES3: a line mesh's vertex at each index position (position, color)
    // as a texel of the lines texture, which grows by doubling, kept
    int32_t rows = (ifirst + ni + BR__TW - 1) / BR__TW;
    if (rows > g->line_rows) {
        int32_t cap = BR__MAX(g->line_rows * 2, 16);
        while (cap < rows) cap *= 2;
        cap = BR__MIN(cap, (int32_t)((e->d.index_bytes / 4 + BR__TW - 1) / BR__TW));
        unsigned t = br__es_dtex(f, cap);
        if (g->line_tex) {
            f->CopyImageSubData(g->line_tex, BR__GL_TEXTURE_2D, 0, 0, 0, 0, t, BR__GL_TEXTURE_2D, 0, 0, 0, 0, BR__TW, g->line_rows, 1);
            f->DeleteTextures(1, &g->line_tex);
        }
        g->bytes += (int64_t)(cap - g->line_rows) * BR__TW * 16;
        g->line_tex = t;
        g->line_rows = cap;
    }
    br_mark mk = br_save(&g->scratch);
    uint32_t *tx = BR__NEW(&g->scratch, uint32_t, 4 * (iz)ni);
    if (tx) {
        for (int32_t k = 0; k < ni; k++) {
            int32_t i = (int32_t)idx[k] - vfirst;
            br__vtx const *q = &v[i >= 0 && i < nv ? i : 0];
            memcpy(tx + 4 * k, q->pos, 12);
            tx[4 * k + 3] = q->col;
        }
        br__es_put(f, g->line_tex, ifirst, ni, tx);
    }
    br_reset(&g->scratch, mk);
}

// One mip level of an RGBA8 picture from the one above (2x2 box), in
// linear light for sRGB data.
static void br__mipdown(uint8_t const *src, int32_t n, uint8_t *dst, b32 srgb)
{
    static float lut[256];
    static int lut_ok;
    if (!lut_ok) {   // a constant table: idempotent, harmless if two threads race
        for (int i = 0; i < 256; i++) lut[i] = br__srgb_to_linear((float)i / 255);
        lut_ok = 1;
    }
    int32_t h = n / 2;
    for (int32_t y = 0; y < h; y++)
        for (int32_t x = 0; x < h; x++)
            for (int k = 0; k < 4; k++) {
                uint8_t const *p = src + ((iz)(2 * y) * n + 2 * x) * 4 + k;
                uint8_t a = p[0], b = p[4], c = p[(iz)n * 4], d = p[(iz)n * 4 + 4];
                float v;
                if (srgb && k < 3) {
                    v = (lut[a] + lut[b] + lut[c] + lut[d]) * 0.25f;
                    v = v <= 0.0031308f ? v * 12.92f : 1.055f * powf(v, 1 / 2.4f) - 0.055f;
                    v *= 255;
                } else {
                    v = (float)(a + b + c + d) * 0.25f;
                }
                dst[((iz)y * h + x) * 4 + k] = (uint8_t)BR__CLAMP(v + 0.5f, 0.0f, 255.0f);
            }
}

static b32 br__gl_tex(br_engine *e, int32_t cls, int32_t layer, int32_t srgb, uint8_t const *rgba)
{
    br__gl *g = e->gl;
    br__glf *f = &g->f;
    int32_t n = br__tex_sizes[cls], levels = 1;
    while ((n >> levels) > 0) levels++;
    if (layer >= g->tcap[srgb][cls]) {
        int32_t cap = BR__MAX(4, g->tcap[srgb][cls] * 2);
        while (cap <= layer) cap *= 2;
        cap = BR__MIN(cap, e->d.max_textures);
        unsigned t;
        f->CreateTextures(BR__GL_TEXTURE_2D_ARRAY, 1, &t);
        f->TextureStorage3D(t, levels, srgb ? BR__GL_SRGB8_ALPHA8 : BR__GL_RGBA8, n, n, cap);
        f->TextureParameteri(t, BR__GL_TEXTURE_MIN_FILTER, BR__GL_LINEAR_MIPMAP_LINEAR);
        f->TextureParameteri(t, BR__GL_TEXTURE_MAG_FILTER, BR__GL_LINEAR);
        f->TextureParameteri(t, BR__GL_TEXTURE_WRAP_S, BR__GL_REPEAT);
        f->TextureParameteri(t, BR__GL_TEXTURE_WRAP_T, BR__GL_REPEAT);
        f->TextureParameterf(t, BR__GL_TEXTURE_MAX_ANISOTROPY, 8);
        unsigned old = g->tarr[srgb][cls];
        if (old) {
            for (int32_t l = 0; l < levels; l++)
                f->CopyImageSubData(old, BR__GL_TEXTURE_2D_ARRAY, l, 0, 0, 0, t, BR__GL_TEXTURE_2D_ARRAY, l, 0, 0, 0,
                                    n >> l, n >> l, g->tcap[srgb][cls]);
            f->DeleteTextures(1, &old);
        }
        g->bytes += (int64_t)(cap - g->tcap[srgb][cls]) * n * n * 4 * 4 / 3;
        g->tarr[srgb][cls] = t;
        g->tcap[srgb][cls] = cap;
    }
    unsigned t = g->tarr[srgb][cls];
    // the levels below 0 together take n*n*4/3 bytes: placed one after another
    uint8_t *buf = (uint8_t *)br_alloc(e->arena, (iz)n * n * 2, 16);
    if (!buf) return 0;
    f->PixelStorei(BR__GL_UNPACK_ALIGNMENT, 1);
    f->TextureSubImage3D(t, 0, 0, 0, layer, n, n, 1, BR__GL_RGBA, BR__GL_UNSIGNED_BYTE, rgba);
    uint8_t const *src = rgba;
    uint8_t *dst = buf;
    for (int32_t l = 1; l < levels; l++) {
        int32_t s2 = n >> (l - 1);
        br__mipdown(src, s2, dst, srgb);
        f->TextureSubImage3D(t, l, 0, 0, layer, s2 / 2, s2 / 2, 1, BR__GL_RGBA, BR__GL_UNSIGNED_BYTE, dst);
        src = dst;
        dst += (iz)(s2 / 2) * (s2 / 2) * 4;
    }
    br__glcheck(e, "texture upload");
    return 1;
}

// ---- Programs ---------------------------------------------------------

// A shader's chunks (see tools/embed.py) as one string in the arena.
static char const *br__join(br_arena *a, char const *const *parts)
{
    iz n = 0;
    for (char const *const *q = parts; *q; q++) n += (iz)strlen(*q);
    char *p = (char *)br_alloc(a, n + 1, 1);
    if (!p) return "";
    n = 0;
    for (char const *const *q = parts; *q; q++) {
        iz k = (iz)strlen(*q);
        memcpy(p + n, *q, (size_t)k);
        n += k;
    }
    return p;
}

// Builds a source: version, defines, the common part, then body with the
// app's hook code inserted at marker.
static br_str br__src(br_arena *a, char const *defs, char const *const *bodyparts, br_str hook, char const *marker)
{
    char const *ver = BR__ES ? "#version 300 es\nprecision highp float;\nprecision highp int;\nprecision highp sampler2D;\n"
                               "precision highp sampler2DArray;\nprecision highp sampler2DShadow;\n"
                               "precision highp sampler2DArrayShadow;\nprecision highp samplerCube;\n"
                               "precision highp usampler2D;\n#define BR_ES 1\n"
                             : "#version 450\n";
    char const *common = br__join(a, br__glsl_common_glsl), *body = br__join(a, bodyparts);
    iz nv = (iz)strlen(ver), nd = (iz)strlen(defs), nc = (iz)strlen(common), nb = (iz)strlen(body);
    br_str r = {0, 0};
    char *p = (char *)br_alloc(a, nv + nd + nc + nb + hook.len + 2, 1);
    if (!p) return r;
    char const *m = marker ? strstr(body, marker) : 0;
    iz at = m ? (iz)(m - body) : nb;
    iz n = 0;
    memcpy(p + n, ver, (size_t)nv); n += nv;
    memcpy(p + n, defs, (size_t)nd); n += nd;
    memcpy(p + n, common, (size_t)nc); n += nc;
    memcpy(p + n, body, (size_t)at); n += at;
    if (hook.len) { memcpy(p + n, hook.data, (size_t)hook.len); n += hook.len; p[n++] = '\n'; }
    memcpy(p + n, body + at, (size_t)(nb - at)); n += nb - at;
    r.data = p;
    r.len = n;
    return r;
}

// GLES3: GLSL ES 3.00 takes no binding qualifiers. Each `layout(binding =
// N)` (a sampler) and `layout(std140, binding = N)` (a uniform block) is
// taken out and recorded, to be set on the program once it links; and
// without clip control, a vertex shader's depth is mapped from brayer's
// zero-to-one to minus-one-to-one after its main.
static br_str br__es_lower(br_engine *e, br_str src, b32 vertex)
{
    br__gl *g = e->gl;
    static char const wrap[] = "\n#undef main\nvoid main() { br_main_zo(); gl_Position.z = 2.0 * gl_Position.z - gl_Position.w; }\n";
    static char const def[] = "#define main br_main_zo\n";
    static char const md[] = "#extension GL_ANGLE_multi_draw : require\n#define BR_MULTIDRAW 1\n";
    char *o = (char *)br_alloc(&g->scratch, src.len + (iz)sizeof wrap + (iz)sizeof def + (iz)sizeof md + 1, 1);
    br_str r = {o, 0};
    if (!o) return src;
    char const *p = src.data, *end = src.data + src.len;
    iz n = 0;
    b32 first = 1;
    while (p < end) {
        if (first && vertex && (g->noclip || g->multidraw) && *p == '\n') {   // after the #version line
            o[n++] = '\n';
            if (g->multidraw) {
                memcpy(o + n, md, sizeof md - 1);
                n += (iz)sizeof md - 1;
            }
            if (g->noclip) {
                memcpy(o + n, def, sizeof def - 1);
                n += (iz)sizeof def - 1;
            }
            p++;
            first = 0;
            continue;
        }
        if (end - p > 7 && !memcmp(p, "layout(", 7)) {
            char const *q = p + 7, *close = q;
            while (close < end && *close != ')') close++;
            char const *b = q;
            while (b + 7 <= close && memcmp(b, "binding", 7)) b++;
            if (b + 7 <= close) {
                int32_t unit = 0;
                char const *d = b + 7;
                while (d < close && (*d == ' ' || *d == '=')) d++;
                while (d < close && *d >= '0' && *d <= '9') unit = unit * 10 + (*d++ - '0');
                // the other qualifiers, kept (std140)
                char const *a0 = q, *a1 = b;
                while (a1 > a0 && (a1[-1] == ' ' || a1[-1] == ',')) a1--;
                if (a1 > a0) {
                    memcpy(o + n, "layout(", 7);
                    n += 7;
                    memcpy(o + n, a0, (size_t)(a1 - a0));
                    n += a1 - a0;
                    o[n++] = ')';
                }
                // the declaration: uniform [precision] type name; or uniform Block {
                char const *t = close + 1, *w[3];
                iz wl[3];
                int nw = 0;
                while (nw < 3 && t < end) {
                    while (t < end && (*t == ' ' || *t == '\n')) t++;
                    char const *w0 = t;
                    while (t < end && ((*t >= 'a' && *t <= 'z') || (*t >= 'A' && *t <= 'Z') || (*t >= '0' && *t <= '9') || *t == '_')) t++;
                    if (t == w0) break;
                    if (!((t - w0 == 5 && !memcmp(w0, "highp", 5)) || (t - w0 == 4 && !memcmp(w0, "lowp", 4)) ||
                          (t - w0 == 7 && !memcmp(w0, "mediump", 7))))
                        w[nw] = w0, wl[nw++] = t - w0;
                }
                while (t < end && *t == ' ') t++;
                b32 block = nw == 2 && t < end && *t == '{';
                char const *nm = block ? w[1] : nw == 3 ? w[2] : 0;
                iz nl = block ? wl[1] : nw == 3 ? wl[2] : 0;
                if (g->nesb == BR__NESB) br__diag(e, BR_D_GL, "GLES3: too many bindings pending");
                if (nm && nl < (iz)sizeof g->esb[0].name && g->nesb < BR__NESB) {
                    memcpy(g->esb[g->nesb].name, nm, (size_t)nl);
                    g->esb[g->nesb].name[nl] = 0;
                    g->esb[g->nesb].unit = unit;
                    g->esb[g->nesb].block = block;
                    g->nesb++;
                }
                p = close + 1;
                if (a1 <= a0) while (p < end && *p == ' ') p++;
                continue;
            }
        }
        o[n++] = *p++;
    }
    if (vertex && g->noclip) {
        memcpy(o + n, wrap, sizeof wrap - 1);
        n += (iz)sizeof wrap - 1;
    }
    r.len = n;
    return r;
}

// Compiled, not looked at: br__finish asks whether it worked.
static unsigned br__shader(br_engine *e, unsigned stage, int32_t st, br_str src)
{
    br__glf *f = &e->gl->f;
    if (e->host.shader) src = e->host.shader(e->host.ctx, st, src, &e->gl->scratch);
    if (BR__ES) src = br__es_lower(e, src, stage == BR__GL_VERTEX_SHADER);
    if (!src.data) return 0;
    unsigned s = f->CreateShader(stage);
    char const *p = src.data;
    int len = (int)src.len;
    f->ShaderSource(s, 1, &p, &len);
    f->CompileShader(s);
    return s;
}

static void br__shaderlog(br_engine *e, unsigned s, b32 prog)
{
    br__glf *f = &e->gl->f;
    char log[2048];
    int n = 0;
    if (prog) f->GetProgramInfoLog(s, (int)sizeof log - 1, &n, log);
    else f->GetShaderInfoLog(s, (int)sizeof log - 1, &n, log);
    log[BR__CLAMP(n, 0, (int)sizeof log - 1)] = 0;
    br__diag(e, BR_D_SHADER, log);
}

// A pending program looked at (waiting for the driver if it is still
// compiling): a failure said (the shader's own log first) and kept as 0;
// GLES3: the bindings its sources asked for set.
static void br__finish(br_engine *e, br__progent *pe)
{
    br__gl *g = e->gl;
    br__glf *f = &g->f;
    if (!pe->pend) return;
    unsigned p = pe->prog;
    int ok = 0;
    if (p) f->GetProgramiv(p, BR__GL_LINK_STATUS, &ok);
    if (!ok) {
        int said = 0;
        unsigned sh[2] = {pe->vs, pe->fs};
        for (int k = 0; k < 2; k++) {
            int c = 1;
            if (sh[k]) f->GetShaderiv(sh[k], BR__GL_COMPILE_STATUS, &c);
            if (!c) br__shaderlog(e, sh[k], 0), said = 1;
        }
        if (!said && p) br__shaderlog(e, p, 1);
        if (p) f->DeleteProgram(p);
        pe->prog = 0;
    }
    for (int32_t i = pe->b0; BR__ES && ok && i < pe->b0 + pe->nb; i++) {
        if (g->esb[i].block) {
            unsigned k = f->GetUniformBlockIndex(p, g->esb[i].name);
            if (k != (unsigned)BR__GL_INVALID_INDEX) f->UniformBlockBinding(p, k, (unsigned)g->esb[i].unit);
        } else {
            int loc = f->GetUniformLocation(p, g->esb[i].name);
            if (loc >= 0) f->ProgramUniform1i(p, loc, g->esb[i].unit);
        }
    }
    if (pe->vs) f->DeleteShader(pe->vs);
    if (pe->fs) f->DeleteShader(pe->fs);
    pe->vs = pe->fs = 0;
    pe->pend = 0;
    if (--g->npend == 0) g->nesb = 0;   // the pool is free again
}

static void br__finish_all(br_engine *e)
{
    br__gl *g = e->gl;
    for (int32_t i = 0; i < g->nprogs && g->npend; i++) br__finish(e, &g->progs[i]);
}

// The program for a kind of pass and a pipeline, begun (compiled and
// linked, not looked at) if it is not yet, and kept; null when the table is full.
// Whether material code may discard (then its depth and shadow passes
// run it too).
static b32 br__discards(br_str s)
{
    for (iz i = 0; i + 7 <= s.len; i++)
        if (!memcmp(s.data + i, "discard", 7)) return 1;
    return 0;
}

// A program's key: what its source depends on (the canonical pipe in
// bits 8 and up): the pass, the alpha mode (testing or not: blending is a
// uniform), the material code; not the sides (a GL state). Depth and
// shadow passes leave the material code out unless it moves vertices or
// may discard.
static uint64_t br__progkey(br_engine *e, int32_t kind, int32_t *pipep)
{
    int32_t pipe = *pipep, a = (pipe >> 7) & 3, c = (pipe >> 2) & 31;
    if (kind == BR__P_MESH || kind == BR__P_DEPTH || kind == BR__P_SHADOW || kind == BR__P_OUTLINE) {
        if (a == 2) a = 0;
        if (kind == BR__P_OUTLINE) a = 0, c = 0;
        if ((kind == BR__P_DEPTH || kind == BR__P_SHADOW) && c > 0 && c <= e->shaders.hi && (e->shaders.gen[c] & 1) &&
            !e->shaderv[c].vertex.len && !br__discards(e->shaderv[c].surface))
            c = 0;
        pipe = a << 7 | c << 2;
    } else
        pipe = 0;   // (the preview: one for every pipeline)
    *pipep = pipe;
    return (uint64_t)kind | (uint64_t)pipe << 8;
}

// The program's entry if it was begun.
static br__progent *br__issue_find(br_engine *e, int32_t kind, int32_t pipe, uint64_t *keyp)
{
    br__gl *g = e->gl;
    uint64_t key = *keyp = br__progkey(e, kind, &pipe);
    for (int32_t i = 0; i < g->nprogs; i++)
        if (g->progs[i].key == key) return &g->progs[i];
    return 0;
}

static br__progent *br__issue(br_engine *e, int32_t kind, int32_t pipe)
{
    br__gl *g = e->gl;
    uint64_t key = 0;
    br__progent *found = br__issue_find(e, kind, pipe, &key);
    if (found) return found;
    pipe = (int32_t)(key >> 8);

    if (g->nprogs >= (int32_t)BR__COUNT(g->progs)) {
        br__diag(e, BR_D_FULL, "too many shader programs");
        return 0;
    }
    if (BR__ES && g->nesb > BR__NESB - 256) br__finish_all(e);   // (room for this one's bindings)
    br_mark mk = br_save(&g->scratch);
    char defs[256];
    defs[0] = 0;
    int32_t b0 = g->nesb;
    int32_t alpha = (pipe >> 7) & 3, sh = (pipe >> 2) & 31;
    br_str none = {0, 0}, vh = none, fh = none;
    if (sh > 0 && sh <= e->shaders.hi && (e->shaders.gen[sh] & 1)) {
        vh = e->shaderv[sh].vertex;
        fh = e->shaderv[sh].surface;
    }
    unsigned vs = 0, fs = 0, p = 0;
    switch (kind) {
    case BR__P_MESH: case BR__P_DEPTH: case BR__P_SHADOW: case BR__P_OUTLINE: case BR__P_PREVIEW: {
        char *d = defs;
        if (kind == BR__P_PREVIEW) strcat(d, "#define BR_PREVIEW 1\n");
        if (alpha == 1 && kind != BR__P_OUTLINE) strcat(d, "#define BR_MASK 1\n");
        if (kind == BR__P_DEPTH || kind == BR__P_SHADOW) strcat(d, "#define BR_DEPTH_ONLY 1\n");
        if (kind == BR__P_SHADOW) strcat(d, "#define BR_SHADOW_PASS 1\n");
        if (kind == BR__P_OUTLINE) strcat(d, "#define BR_OUTLINE_PASS 1\n");
        if (vh.len) strcat(d, "#define BR_VERTEX_HOOK 1\n");
        if (fh.len) strcat(d, "#define BR_SURFACE_HOOK 1\n");
        vs = br__shader(e, BR__GL_VERTEX_SHADER, 0, br__src(&g->scratch, d, br__glsl_mesh_vert, vh, "//@VERTEX"));
        fs = br__shader(e, BR__GL_FRAGMENT_SHADER, 1, br__src(&g->scratch, d, br__glsl_mesh_frag, fh, "//@SURFACE"));
        break;
    }
    case BR__P_LINE:
        vs = br__shader(e, BR__GL_VERTEX_SHADER, 0, br__src(&g->scratch, "", br__glsl_line_vert, none, 0));
        fs = br__shader(e, BR__GL_FRAGMENT_SHADER, 1, br__src(&g->scratch, "", br__glsl_line_frag, none, 0));
        break;
    case BR__P_ENV: case BR__P_DFG: {
        char const *const *body = kind == BR__P_ENV ? br__glsl_env_comp : br__glsl_dfg_comp;
        if (BR__ES) {   // drawn: a fragment shader over each target
            vs = br__shader(e, BR__GL_VERTEX_SHADER, 0, br__src(&g->scratch, "", br__glsl_fs_vert, none, 0));
            fs = br__shader(e, BR__GL_FRAGMENT_SHADER, 1, br__src(&g->scratch, "", body, none, 0));
            break;
        }
        vs = br__shader(e, BR__GL_COMPUTE_SHADER, 2, br__src(&g->scratch, "", body, none, 0));
        break;
    }
    default: {
        char const *const *body = kind == BR__P_SKY ? br__glsl_sky_frag : kind == BR__P_GRID ? br__glsl_grid_frag
                         : kind == BR__P_AO ? br__glsl_ao_frag : kind == BR__P_AOBLUR ? br__glsl_aoblur_frag
                         : kind == BR__P_BLOOMDOWN ? br__glsl_bloomdown_frag
                         : kind == BR__P_BLOOMUP ? br__glsl_bloomup_frag : kind == BR__P_POST ? br__glsl_post_frag
                         : br__glsl_copy_frag;
        vs = br__shader(e, BR__GL_VERTEX_SHADER, 0, br__src(&g->scratch, "", kind == BR__P_GRID ? br__glsl_grid_vert : br__glsl_fs_vert, none, 0));
        fs = br__shader(e, BR__GL_FRAGMENT_SHADER, 1, br__src(&g->scratch, "", body, none, 0));
        break;
    }
    }
    b32 compute = !BR__ES && (kind == BR__P_ENV || kind == BR__P_DFG);
    if (vs && (fs || compute)) {
        p = g->f.CreateProgram();
        g->f.AttachShader(p, vs);
        if (fs) g->f.AttachShader(p, fs);
        g->f.LinkProgram(p);
    }
    br_reset(&g->scratch, mk);
    br__progent *pe = &g->progs[g->nprogs++];
    pe->key = key;
    pe->prog = p;   // a failure is kept too (as 0): not retried every frame
    pe->vs = vs;
    pe->fs = fs;
    pe->pend = 1;
    pe->b0 = b0;
    pe->nb = g->nesb - b0;
    g->npend++;
    return pe;
}

// Whether a pending program has finished compiling (asked without
// waiting; a driver that cannot say: yes).
static b32 br__compiled(br_engine *e, br__progent *pe)
{
    br__gl *g = e->gl;
    if (!pe->pend || !pe->prog || g->cstatus < 0) return 1;
    int done = 1;
    g->f.GetProgramiv(pe->prog, BR__GL_COMPLETION_STATUS, &done);
    if (!g->cstatus) {   // asked once whether the driver knows it (see br_view_warm)
        g->cstatus = 1;
        if (!BR__WEB && g->f.GetError()) {
            while (g->f.GetError()) {}
            g->cstatus = -1, done = 1;
        }
    }
    return done != 0;
}

// The program, built on first use (waited for) and kept; 0 when it
// fails to build (the draws using it are skipped). In a preview frame
// (nowait) a program still compiling is 0 too: what needs it is left out.
static unsigned br__prog(br_engine *e, int32_t kind, int32_t pipe)
{
    br__progent *pe = br__issue(e, kind, pipe);
    if (!pe) return 0;
    if (pe->pend && e->gl->nowait && !br__compiled(e, pe)) return 0;
    if (pe->pend) br__finish(e, pe);
    return pe->prog;
}

static int br__loc(br_engine *e, unsigned p, char const *name) { return e->gl->f.GetUniformLocation(p, name); }

// ---- Targets ----------------------------------------------------------

static unsigned br__tex2d(br__glf *f, unsigned fmt, int32_t w, int32_t h, unsigned filter)
{
    unsigned t;
    f->CreateTextures(BR__GL_TEXTURE_2D, 1, &t);
    f->TextureStorage2D(t, 1, fmt, w, h);
    f->TextureParameteri(t, BR__GL_TEXTURE_MIN_FILTER, (int)filter);
    f->TextureParameteri(t, BR__GL_TEXTURE_MAG_FILTER, (int)filter);
    f->TextureParameteri(t, BR__GL_TEXTURE_WRAP_S, BR__GL_CLAMP_TO_EDGE);
    f->TextureParameteri(t, BR__GL_TEXTURE_WRAP_T, BR__GL_CLAMP_TO_EDGE);
    return t;
}

static unsigned br__fbo(br__glf *f, unsigned color, unsigned depth)
{
    unsigned fb;
    f->CreateFramebuffers(1, &fb);
    if (color) f->NamedFramebufferTexture(fb, BR__GL_COLOR_ATTACHMENT0, color, 0);
    else f->NamedFramebufferDrawBuffer(fb, 0);
    if (depth) f->NamedFramebufferTexture(fb, BR__GL_DEPTH_ATTACHMENT, depth, 0);
    return fb;
}

static void br__gl_view_release(br_engine *e, br__vgl *g)
{
    if (!e->gl || !g || !g->built) return;
    br__glf *f = &e->gl->f;
    if (BR__ES && g->msaa > 1) {   // (GLES3: renderbuffers)
        unsigned rb[2] = {g->ms_color, g->ms_depth};
        f->DeleteRenderbuffers(2, rb);
        g->ms_color = g->ms_depth = 0;
    }
    unsigned t[] = {g->out_tex, g->out_depth, g->ms_color, g->ms_depth, g->hdr_tex, g->pre_depth, g->ao_tex[0], g->ao_tex[1],
                    g->acc_tex, g->mask_tex, g->shadow_tex, g->bloom_tex[0], g->bloom_tex[1], g->bloom_tex[2],
                    g->bloom_tex[3], g->bloom_tex[4], g->bloom_tex[5]};
    if (g->spot_tex) f->DeleteTextures(1, &g->spot_tex);
    if (g->spot_fbo) f->DeleteFramebuffers(1, &g->spot_fbo);
    unsigned fb[] = {g->out_fbo, g->ms_fbo, g->hdr_fbo, g->pre_fbo, g->ao_fbo[0], g->ao_fbo[1], g->acc_fbo, g->mask_fbo,
                     g->shadow_fbo[0], g->shadow_fbo[1], g->shadow_fbo[2], g->shadow_fbo[3], g->bloom_fbo[0],
                     g->bloom_fbo[1], g->bloom_fbo[2], g->bloom_fbo[3], g->bloom_fbo[4], g->bloom_fbo[5]};
    for (int i = 0; i < (int)BR__COUNT(t); i++) if (t[i]) f->DeleteTextures(1, &t[i]);
    for (int i = 0; i < (int)BR__COUNT(fb); i++) if (fb[i]) f->DeleteFramebuffers(1, &fb[i]);
    for (int i = 0; i < 4 && !BR__ES; i++) if (g->qused[i] || g->q[i][0]) f->DeleteQueries(BR_NPASSES + 1, g->q[i]);
    for (int i = 0; i < 2; i++) {
        if (g->rb_sync[i]) f->DeleteSync(g->rb_sync[i]);
        if (g->rb_buf[i]) f->DeleteBuffers(1, &g->rb_buf[i]);
    }
    memset(g, 0, sizeof *g);
}

static void br__gl_view_free(br_engine *e, br__view *v)
{
    if (v && v->g) br__gl_view_release(e, v->g);
}

static uint32_t br__gl_view_texture(br__view *v)
{
    return v->g ? v->g->out_tex : 0;
}

static uint32_t br__feat(br__view *v)
{
    // a preview: the background and grid, drawn straight to the output
    if (v->preview_now) return v->d.features & (BR_SKY | BR_GRID);
    uint32_t f = v->d.features;
    if (f & (BR_BLOOM | BR_AO | BR_OUTLINE | BR_REFINE)) f |= BR_HDR;
    if (v->d.scale > 0 && v->d.scale != 1) f |= BR_HDR;
    if (v->d.grade_gain.x != 0 || v->d.grade_gain.y != 0 || v->d.grade_gain.z != 0 || v->d.grade_saturation != 0 ||
        v->d.grade_contrast != 0 || v->d.vignette != 0)
        f |= BR_HDR;
    return f;
}

// (Re)builds the view's targets when its size or features changed.
static b32 br__targets(br_engine *e, br__view *v)
{
    br__gl *G = e->gl;
    br__glf *f = &G->f;
    if (!v->g) v->g = BR__NEW(e->arena, br__vgl, 1);
    br__vgl *g = v->g;
    if (!g) return 0;
    int32_t w = BR__CLAMP(v->d.width, 1, 16384), h = BR__CLAMP(v->d.height, 1, 16384);
    float sc = v->d.scale > 0 ? BR__CLAMP(v->d.scale, 0.1f, 2.0f) : 1;
    int32_t rw = BR__MAX(1, (int32_t)((float)w * sc + 0.5f)), rh = BR__MAX(1, (int32_t)((float)h * sc + 0.5f));
    int32_t ms = v->d.msaa > 0 ? v->d.msaa : 4, maxs = 1;
    f->GetIntegerv(BR__GL_MAX_SAMPLES, &maxs);
    ms = ms >= 8 ? 8 : ms >= 4 ? 4 : ms >= 2 ? 2 : 1;
    ms = BR__MIN(ms, BR__MAX(maxs, 1));
    uint32_t feat = br__feat(v);
    int32_t ssize = v->d.shadow_size > 0 ? BR__CLAMP(v->d.shadow_size, 256, 8192) : 2048;
    int32_t nc = v->d.cascades > 0 ? BR__CLAMP(v->d.cascades, 1, 4) : 3;
    if (g->built && g->w == w && g->h == h && g->rw == rw && g->rh == rh && g->msaa == ms && g->feat == feat &&
        (!(feat & BR_SHADOWS) || (g->shadow_n == ssize && g->shadow_c == nc)))
        return 1;
    br__gl_view_release(e, g);
    g->w = w; g->h = h; g->rw = rw; g->rh = rh; g->msaa = ms; g->feat = feat;
    g->post = (feat & BR_HDR) != 0;
    int64_t px = (int64_t)rw * rh;
    g->out_tex = br__tex2d(f, BR__GL_SRGB8_ALPHA8, w, h, BR__GL_LINEAR);
    g->bytes = (int64_t)w * h * 4;
    unsigned cfmt = g->post ? BR__GL_RGBA16F : BR__GL_SRGB8_ALPHA8;
    if (ms > 1 && BR__ES) {
        // GLES3 has no multisampled textures: renderbuffers, resolved by a
        // blit before the passes that read the picture
        f->CreateRenderbuffers(1, &g->ms_color);
        f->NamedRenderbufferStorageMultisample(g->ms_color, ms, cfmt, rw, rh);
        f->CreateRenderbuffers(1, &g->ms_depth);
        f->NamedRenderbufferStorageMultisample(g->ms_depth, ms, BR__GL_DEPTH_COMPONENT32F, rw, rh);
        f->CreateFramebuffers(1, &g->ms_fbo);
        f->NamedFramebufferRenderbuffer(g->ms_fbo, BR__GL_COLOR_ATTACHMENT0, BR__GL_RENDERBUFFER, g->ms_color);
        f->NamedFramebufferRenderbuffer(g->ms_fbo, BR__GL_DEPTH_ATTACHMENT, BR__GL_RENDERBUFFER, g->ms_depth);
        g->bytes += px * ms * ((g->post ? 8 : 4) + 4);
    } else if (ms > 1) {
        f->CreateTextures(BR__GL_TEXTURE_2D_MULTISAMPLE, 1, &g->ms_color);
        f->TextureStorage2DMultisample(g->ms_color, ms, cfmt, rw, rh, 1);
        f->CreateTextures(BR__GL_TEXTURE_2D_MULTISAMPLE, 1, &g->ms_depth);
        f->TextureStorage2DMultisample(g->ms_depth, ms, BR__GL_DEPTH_COMPONENT32F, rw, rh, 1);
        g->ms_fbo = br__fbo(f, g->ms_color, g->ms_depth);
        g->bytes += px * ms * ((g->post ? 8 : 4) + 4);
    } else if (!g->post) {
        g->out_depth = br__tex2d(f, BR__GL_DEPTH_COMPONENT32F, w, h, BR__GL_NEAREST);
        g->bytes += px * 4;
    }
    g->out_fbo = br__fbo(f, g->out_tex, g->out_depth);
    if (g->post) {
        g->hdr_tex = br__tex2d(f, BR__GL_RGBA16F, rw, rh, BR__GL_LINEAR);
        unsigned d = 0;
        if (ms == 1) {
            d = g->ms_depth = br__tex2d(f, BR__GL_DEPTH_COMPONENT32F, rw, rh, BR__GL_NEAREST);
            g->bytes += px * 4;
        }
        g->hdr_fbo = br__fbo(f, g->hdr_tex, d);
        g->bytes += px * 8;
        if (feat & BR_REFINE) {
            g->acc_tex = br__tex2d(f, BR__GL_RGBA16F, rw, rh, BR__GL_LINEAR);
            g->acc_fbo = br__fbo(f, g->acc_tex, 0);
            g->bytes += px * 8;
        }
    }
    if (feat & BR_AO) {   // the prepass depth, single-sampled, for occlusion
        // planes stay planes (GLES3: depth is not filterable)
        g->pre_depth = br__tex2d(f, BR__GL_DEPTH_COMPONENT32F, rw, rh, BR__ES ? BR__GL_NEAREST : BR__GL_LINEAR);
        g->pre_fbo = br__fbo(f, 0, g->pre_depth);
        g->bytes += px * 4;
    }
    if (feat & BR_AO) {
        int32_t aw = BR__MAX(1, rw / 2), ah = BR__MAX(1, rh / 2);
        for (int i = 0; i < 2; i++) {
            g->ao_tex[i] = br__tex2d(f, BR__GL_RG16F, aw, ah, BR__GL_LINEAR);
            g->ao_fbo[i] = br__fbo(f, g->ao_tex[i], 0);
        }
        g->bytes += (int64_t)aw * ah * 8;
    }
    if (feat & BR_BLOOM) {
        int32_t bw = rw / 4, bh = rh / 4;   // from a quarter of the picture down
        g->nbloom = 0;
        while (g->nbloom < 5 && bw >= 4 && bh >= 4) {
            g->bloom_tex[g->nbloom] = br__tex2d(f, BR__GL_RGBA16F, bw, bh, BR__GL_LINEAR);
            g->bloom_fbo[g->nbloom] = br__fbo(f, g->bloom_tex[g->nbloom], 0);
            g->bytes += (int64_t)bw * bh * 8;
            g->nbloom++;
            bw /= 2;
            bh /= 2;
        }
    }
    if (feat & BR_OUTLINE) {
        g->mask_tex = br__tex2d(f, BR__GL_R8, rw, rh, BR__GL_NEAREST);
        g->mask_fbo = br__fbo(f, g->mask_tex, 0);
        g->bytes += px;
    }
    if (feat & BR_SHADOWS) {
        f->CreateTextures(BR__GL_TEXTURE_2D_ARRAY, 1, &g->shadow_tex);
        f->TextureStorage3D(g->shadow_tex, 1, BR__GL_DEPTH_COMPONENT32F, ssize, ssize, nc);
        f->TextureParameteri(g->shadow_tex, BR__GL_TEXTURE_MIN_FILTER, BR__GL_LINEAR);
        f->TextureParameteri(g->shadow_tex, BR__GL_TEXTURE_MAG_FILTER, BR__GL_LINEAR);
        f->TextureParameteri(g->shadow_tex, BR__GL_TEXTURE_WRAP_S, BR__GL_CLAMP_TO_EDGE);
        f->TextureParameteri(g->shadow_tex, BR__GL_TEXTURE_WRAP_T, BR__GL_CLAMP_TO_EDGE);
        f->TextureParameteri(g->shadow_tex, BR__GL_TEXTURE_COMPARE_MODE, BR__GL_COMPARE_REF_TO_TEXTURE);
        f->TextureParameteri(g->shadow_tex, BR__GL_TEXTURE_COMPARE_FUNC, BR__GL_LEQUAL);
        for (int i = 0; i < nc; i++) {
            f->CreateFramebuffers(1, &g->shadow_fbo[i]);
            f->NamedFramebufferTextureLayer(g->shadow_fbo[i], BR__GL_DEPTH_ATTACHMENT, g->shadow_tex, 0, i);
            f->NamedFramebufferDrawBuffer(g->shadow_fbo[i], 0);
        }
        g->shadow_n = ssize;
        g->shadow_c = nc;
        g->bytes += (int64_t)ssize * ssize * 4 * nc;
    }
    for (int i = 0; i < 4 && !BR__ES; i++) f->GenQueries(BR_NPASSES + 1, g->q[i]);   // (GLES3: no timer queries)
    g->built = 1;
    br__glcheck(e, "view targets");
    return 1;
}

// ---- Frame preparation (CPU) ------------------------------------------

typedef struct { uint64_t key; uint32_t slot, mesh; } br__ent;

// Sorts by key, 8 bits a pass, skipping passes where every key has the
// same byte (most of them: pipelines and meshes are few).
static void br__sort(br__ent *a, br__ent *tmp, int32_t n)
{
    for (int pass = 0; pass < 8; pass++) {
        int sh = pass * 8;
        int32_t cnt[256];
        memset(cnt, 0, sizeof cnt);
        for (int32_t i = 0; i < n; i++) cnt[(a[i].key >> sh) & 255]++;
        b32 one = 0;
        for (int k = 0; k < 256; k++) if (cnt[k] == n) one = 1;
        if (one) continue;
        int32_t sum = 0;
        for (int k = 0; k < 256; k++) { int32_t c = cnt[k]; cnt[k] = sum; sum += c; }
        for (int32_t i = 0; i < n; i++) tmp[cnt[(a[i].key >> sh) & 255]++] = a[i];
        memcpy(a, tmp, (size_t)n * sizeof *a);
    }
}

// Orders entries whose keys are only (pipeline, mesh), as shadow and
// outline lists are: a few distinct keys, so one counting pass through a
// small hash of them and one scatter, instead of a radix sort. Falls back
// to br__sort when there are too many distinct keys.
static void br__group(br__ent *a, br__ent *tmp, int32_t n)
{
    enum { HB = 10, HN = 1 << HB };
    uint64_t keys[HN];
    int32_t cnt[HN], used[HN], nu = 0;
    for (int32_t k = 0; k < HN; k++) cnt[k] = -1;
    for (int32_t k = 0; k < n; k++) {
        uint32_t h = (uint32_t)((a[k].key >> 32) * 2654435761u) >> (32 - HB);
        while (cnt[h] >= 0 && keys[h] != a[k].key) h = (h + 1) & (HN - 1);
        if (cnt[h] < 0) {
            if (nu >= HN / 2) { br__sort(a, tmp, n); return; }
            keys[h] = a[k].key;
            cnt[h] = 0;
            used[nu++] = (int32_t)h;
        }
        cnt[h]++;
    }
    // groups in key order (pipelines then meshes), as br__sort would give
    for (int32_t x = 1; x < nu; x++) {
        int32_t y = x, t = used[x];
        while (y > 0 && keys[used[y - 1]] > keys[t]) { used[y] = used[y - 1]; y--; }
        used[y] = t;
    }
    int32_t sum = 0;
    for (int32_t x = 0; x < nu; x++) { int32_t c = cnt[used[x]]; cnt[used[x]] = sum; sum += c; }
    for (int32_t k = 0; k < n; k++) {
        uint32_t h = (uint32_t)((a[k].key >> 32) * 2654435761u) >> (32 - HB);
        while (keys[h] != a[k].key) h = (h + 1) & (HN - 1);
        tmp[cnt[h]++] = a[k];
    }
    memcpy(a, tmp, (size_t)n * sizeof *a);
}

static b32 br__box_in(br_v4 const *pl, int32_t np, br_v3 lo, br_v3 hi)
{
    for (int32_t k = 0; k < np; k++) {
        br_v4 p = pl[k];
        float x = p.x >= 0 ? hi.x : lo.x, y = p.y >= 0 ? hi.y : lo.y, z = p.z >= 0 ? hi.z : lo.z;
        if (p.x * x + p.y * y + p.z * z + p.w < 0) return 0;
    }
    return 1;
}

// 0: the box is outside a plane; 2: inside all; 1: partly.
static int32_t br__box_class(br_v4 const *pl, int32_t np, br_v3 lo, br_v3 hi)
{
    int32_t r = 2;
    for (int32_t k = 0; k < np; k++) {
        br_v4 p = pl[k];
        float x = p.x >= 0 ? hi.x : lo.x, y = p.y >= 0 ? hi.y : lo.y, z = p.z >= 0 ? hi.z : lo.z;
        if (p.x * x + p.y * y + p.z * z + p.w < 0) return 0;
        float nx = p.x >= 0 ? lo.x : hi.x, ny = p.y >= 0 ? lo.y : hi.y, nz = p.z >= 0 ? lo.z : hi.z;
        if (p.x * nx + p.y * ny + p.z * nz + p.w < 0) r = 1;
    }
    return r;
}

static int32_t br__pipe_of(br_engine *e, int32_t i)
{
    int32_t m = e->mat[i];
    if (m && !(e->mats.gen[m] & 1)) m = 0;
    int32_t pipe = m ? e->matv[m].pipe : 0;
    if (e->meshv[e->mesh[i]].lines) pipe |= 2;
    if (e->tint[i].w < 0.999f && ((pipe >> 7) & 3) != 2) pipe = (pipe & ~(3 << 7)) | 2 << 7;
    return pipe;
}

// Appends draws for n sorted entries: same pipeline and mesh in a row
// become one instanced command.
static void br__batches(br_engine *e, br__lists *L, br__ent const *a, int32_t n, int32_t *out_b0, int32_t *out_b1)
{
    *out_b0 = L->nbatches;
    int32_t lastpipe = -1, lastmesh = -1;
    for (int32_t k = 0; k < n; k++) {
        int32_t pipe = (int32_t)(a[k].key >> 48), ms = (int32_t)a[k].mesh;
        if (pipe != lastpipe) {
            br__batch *b = &L->batches[L->nbatches++];
            b->first = L->ncmds;
            b->count = 0;
            b->pipe = pipe;
            lastpipe = pipe;
            lastmesh = -1;
        }
        br__batch *b = &L->batches[L->nbatches - 1];
        if (ms == lastmesh) {
            L->cmds[L->ncmds - 1].instances++;
        } else {
            br__mesh *m = &e->meshv[ms];
            br__cmd *c = &L->cmds[L->ncmds++];
            if (pipe & 2) {   // lines: a DrawArraysIndirect command
                c->count = (uint32_t)(m->icount / 2 * 6);
                c->instances = 1;
                c->first = (uint32_t)m->ifirst * 3;
                c->base = (uint32_t)L->nslots;
                c->baseinst = 0;
            } else {
                c->count = (uint32_t)m->icount;
                c->instances = 1;
                c->first = (uint32_t)m->ifirst;
                c->base = BR__ES ? 0 : (uint32_t)m->vfirst;   // (GLES3: absolute indices)
                c->baseinst = (uint32_t)L->nslots;
            }
            b->count++;
            lastmesh = ms;
        }
        L->slots[L->nslots++] = a[k].slot;
    }
    *out_b1 = L->nbatches;
}

static uint32_t br__dq(float d)
{
    float q = log2f(1 + BR__MAX(d, 0.0f)) * 2048;
    return (uint32_t)BR__CLAMP(q, 0.0f, 65535.0f);
}

typedef struct {
    br_engine *e;
    br_v4 const *pl;
    int32_t np;
    uint32_t layers;
    br_v3 eye, fwd;
    br__ent *out;
    int32_t *cnt;
    int32_t chunk;
    float minpx, pxk;   // small-feature culling: pixels per metre at distance 1 (ortho: per metre)
    b32 ortho;
} br__culljob;

static void br__cull_chunk(void *arg, int32_t c, int32_t w)
{
    (void)w;
    br__culljob *j = (br__culljob *)arg;
    br_engine *e = j->e;
    int32_t a = c * j->chunk, b = BR__MIN(a + j->chunk, e->ndrawable), n = 0;
    br__ent *o = j->out + a;
    int32_t cls = 1;
    for (int32_t k = a; k < b; k++) {
        if ((k & 63) == 0) {   // a new block: out, in or partly in
            cls = br__box_class(j->pl, j->np, e->blo[k / 64], e->bhi[k / 64]);
            if (!cls) { k += 63; continue; }
        }
        br__dhot const *h = &e->dhot[k];
        if ((h->bits & BR__DH_HIDDEN) || !(h->layers & j->layers)) continue;
        if (cls == 1 && !br__box_in(j->pl, j->np, h->lo, h->hi)) continue;
        br_v3 ctr = br__mul(br__add(h->lo, h->hi), 0.5f);
        float dist = br__dot(br__sub(ctr, j->eye), j->fwd);
        if (j->minpx > 0) {
            float r = br__len(br__sub(h->hi, h->lo)) * 0.5f;
            float px = j->ortho ? r * j->pxk : (dist > r ? r * j->pxk / dist : 1e30f);
            if (px < j->minpx) continue;
        }
        int32_t pipe = h->pipe, ms = h->mesh;
        int32_t i = (int32_t)h->slot;
        uint32_t dq = br__dq(dist);
        uint64_t key;
        if (((pipe >> 7) & 3) == 2) key = (uint64_t)pipe << 48 | (uint64_t)(65535 - dq) << 32 | (uint64_t)ms << 16;
        else key = (uint64_t)pipe << 48 | (uint64_t)ms << 32 | (uint64_t)dq << 16;
        o[n].key = key;
        o[n].slot = (uint32_t)i;
        o[n].mesh = (uint32_t)ms;
        n++;
    }
    j->cnt[c] = n;
}

// The nodes a view sees, sorted into batches; in chunks on the workers,
// joined in chunk order (the same result with any number of threads).
static int32_t br__cull(br_engine *e, br__lists *L, br_v4 const *pl, int32_t np, uint32_t layers, br_v3 eye, br_v3 fwd,
                        br__ent *ents, br__ent *tmp, int32_t *b0, int32_t *b1, float minpx, br__cammats const *cm)
{
    br__culljob j;
    j.e = e; j.pl = pl; j.np = np; j.layers = layers; j.eye = eye; j.fwd = fwd; j.out = ents;
    j.minpx = minpx;
    j.ortho = cm->proj.m[15] != 0;
    j.pxk = cm->proj.m[5] * (float)cm->h * 0.5f;
    j.chunk = 4096;   // whole blocks of 64
    int32_t nch = (e->ndrawable + j.chunk - 1) / j.chunk;
    int32_t cnts[1024];
    int32_t *cnt = nch <= 1024 ? cnts : (int32_t *)br_alloc(&e->gl->scratch, (iz)nch * 4, 4);
    if (!cnt) { *b0 = *b1 = L->nbatches; return 0; }
    j.cnt = cnt;
    if (e->host.workers && e->host.workers->run && nch > 1) e->host.workers->run(e->host.workers->ctx, nch, br__cull_chunk, &j);
    else for (int32_t c = 0; c < nch; c++) br__cull_chunk(&j, c, 0);
    int32_t n = 0;
    for (int32_t c = 0; c < nch; c++) {
        if (n != c * j.chunk) memmove(ents + n, ents + (iz)c * j.chunk, (size_t)cnt[c] * sizeof *ents);
        n += cnt[c];
    }
    br__sort(ents, tmp, n);
    br__batches(e, L, ents, n, b0, b1);
    return n;
}

// The frame's uniform block (std140; mirrors BrFrame in common.glsl).
typedef struct {
    float vp[16], view[16], proj[16], ivp[16];
    float shadow[4][16];
    float eye[4], sun_dir[4], sun_color[4], viewport[4], cluster[4], cluster2[4], splits[4], shadowp[4], texel[4];
    float env[4], fog[4], fog_color[4], sh[9][4], sky_zen[4], sky_hor[4], sky_gnd[4], misc[4], jitter[4];
    float grid[4], grid_color[4], outline[3][4], outline_p[4], fwd[4], bloom[4], grade[4], gain[4];
    float es[4];   // GLES3: texel offsets of the light indices, lights, materials
} br__ubo;


static float br__halton(int32_t i, int32_t b)
{
    float f = 1, r = 0;
    while (i > 0) {
        f /= (float)b;
        r += f * (float)(i % b);
        i /= b;
    }
    return r;
}

// Lights into GPU records, and binned into clusters (view-space tiles by
// exponential depth slices), as Filament froxelizes: on the CPU, where a
// few hundred lights cost microseconds.
// A perspective projection with depth 0 (near) .. 1 (far), not reversed:
// spot shadow maps.
static br_m4 br__persp01(float fovy, float n, float f)
{
    br_m4 m;
    memset(&m, 0, sizeof m);
    float t = 1 / tanf(fovy * 0.5f);
    m.m[0] = t;
    m.m[5] = t;
    m.m[10] = f / (n - f);
    m.m[11] = -1;
    m.m[14] = n * f / (n - f);
    return m;
}

enum { BR__SPOTS = 16, BR__SPOT_TILE = 512 };
typedef struct { int32_t light, glight; br_m4 lvp; } br__spotreq;   // one per atlas tile

static void br__lights(br_engine *e, br__cammats const *cm, br__ubo *u, br__glight **out_l, int32_t *out_nl,
                       uint32_t **out_cl, uint32_t **out_idx, int32_t *out_nidx, int32_t *sun_shadow,
                       b32 spot_shadows, br__spotreq *spots, int32_t *nspots)
{
    *nspots = 0;
    br_arena *sa = &e->gl->scratch;
    int32_t nmax = e->lights.hi + 1;
    br__glight *gl = BR__NEW(sa, br__glight, nmax + 1);
    br_v4 *sph = BR__NEW(sa, br_v4, nmax + 1);   // view-space centre (z forward positive), radius
    int32_t nl = 0;
    *sun_shadow = 0;
    u->sun_dir[3] = 0;
    float sun_best = -1;
    for (int32_t s = 1; s <= e->lights.hi && gl && sph; s++) {
        if (!(e->lights.gen[s] & 1)) continue;
        br_lightdesc const *d = &e->lightv[s].d;
        br_v3 pos = d->position, dir = d->direction;
        int32_t p = d->parent.id ? br__slot(&e->nodes, d->parent.id) : 0;
        if (p > 0) {
            br_m4 w = br__world_m4(e, p);
            pos = br_m4_point(&w, pos);
            dir = br__m4dir(&w, dir);
        }
        dir = br__norm(dir);
        if (dir.x == 0 && dir.y == 0 && dir.z == 0) dir = br__v3(0, -1, 0);
        br_v3 col = d->color;
        if (col.x == 0 && col.y == 0 && col.z == 0) col = br__v3(1, 1, 1);
        col = br__mul(col, d->intensity);
        if (d->kind == BR_SUN) {
            float lum = col.x + col.y + col.z + (d->shadows ? 1e6f : 0);
            if (lum > sun_best) {
                sun_best = lum;
                u->sun_dir[0] = -dir.x; u->sun_dir[1] = -dir.y; u->sun_dir[2] = -dir.z; u->sun_dir[3] = 1;
                u->sun_color[0] = col.x; u->sun_color[1] = col.y; u->sun_color[2] = col.z;
                *sun_shadow = d->shadows != 0;
            }
            continue;
        }
        float imax = BR__MAX(col.x, BR__MAX(col.y, col.z));
        float range = d->range > 0 ? d->range : sqrtf(imax * 256 / 3);
        if (range <= 0 || imax <= 0) continue;
        br__glight *g = &gl[nl];
        g->pos[0] = pos.x; g->pos[1] = pos.y; g->pos[2] = pos.z; g->pos[3] = 1 / (range * range);
        g->color[0] = col.x; g->color[1] = col.y; g->color[2] = col.z; g->color[3] = d->kind == BR_SPOT ? 2.0f : 1.0f;
        g->dir[0] = dir.x; g->dir[1] = dir.y; g->dir[2] = dir.z; g->dir[3] = 0;
        float co = cosf(BR__CLAMP(d->outer > 0 ? d->outer : 0.6f, 0.01f, 3.1f)), ci = cosf(BR__CLAMP(d->inner, 0.0f, 3.1f));
        if (ci <= co) ci = co + 1e-3f;
        g->spot[0] = 1 / (ci - co);
        g->spot[1] = -co / (ci - co);
        memset(g->shadow, 0, sizeof g->shadow);
        int32_t ntiles = d->kind == BR_SPOT ? 1 : 6;
        if (spot_shadows && d->shadows && *nspots + ntiles <= BR__SPOTS) {
            int32_t t0 = *nspots;
            float fov = d->kind == BR_SPOT ? 2 * BR__CLAMP(d->outer > 0 ? d->outer : 0.6f, 0.05f, 1.45f) + 0.05f : 1.658f;   // 95 degrees a cube face
            br_m4 proj = br__persp01(fov, BR__MAX(range * 0.002f, 0.02f), range);
            for (int32_t f = 0; f < ntiles; f++) {
                br_v3 fwd = dir, up = fabsf(dir.y) < 0.99f ? br__v3(0, 1, 0) : br__v3(1, 0, 0);
                if (ntiles == 6) {   // faces +x -x +y -y +z -z, as the shader picks them
                    float sg = (f & 1) ? -1.0f : 1.0f;
                    fwd = f < 2 ? br__v3(sg, 0, 0) : f < 4 ? br__v3(0, sg, 0) : br__v3(0, 0, sg);
                    up = f == 2 || f == 3 ? br__v3(0, 0, 1) : br__v3(0, 1, 0);
                }
                int32_t t = (*nspots)++;
                spots[t].light = s * 8 + f;
                spots[t].glight = nl;
                spots[t].lvp = br_m4_mul(proj, br__lookat(pos, br__add(pos, fwd), up));
            }
            g->shadow[0] = (float)t0;
            g->shadow[3] = 1;
            g->dir[3] = 2 * tanf(fov * 0.5f) / (float)BR__SPOT_TILE;   // texel size per metre of distance
        }
        br_v3 vpos = br_m4_point(&cm->view, pos);
        sph[nl] = br__v4(vpos.x, vpos.y, -vpos.z, range);
        nl++;
    }
    // clusters: z slices from near to the farthest light
    float zn = BR__MAX(cm->near, 0.05f), zf = zn * 2;
    for (int32_t i = 0; i < nl; i++) zf = BR__MAX(zf, sph[i].z + sph[i].w);
    zf = BR__MIN(zf, 100000.0f);
    float scale = (float)BR__CZ / logf(zf / zn), bias = -logf(zn) * scale;
    u->cluster[0] = BR__CX; u->cluster[1] = BR__CY; u->cluster[2] = BR__CZ; u->cluster[3] = scale;
    u->cluster2[0] = zn;
    u->cluster2[1] = (float)((cm->w + BR__CX - 1) / BR__CX);
    u->cluster2[2] = (float)((cm->h + BR__CY - 1) / BR__CY);
    u->cluster2[3] = bias;
    int32_t ncl = BR__CX * BR__CY * BR__CZ;
    uint32_t *cl = BR__NEW(sa, uint32_t, 2 * ncl);
    int32_t *rng = BR__NEW(sa, int32_t, 6 * (nl + 1));
    int32_t nidx = 0;
    if (cl && rng) {
        float tx = u->cluster2[1], ty = u->cluster2[2];
        for (int32_t i = 0; i < nl; i++) {
            br_v4 s = sph[i];
            int32_t *r = rng + 6 * i;
            float z0 = s.z - s.w, z1 = s.z + s.w;
            if (z1 < zn) { r[0] = 1; r[1] = 0; continue; }   // behind the camera
            r[4] = BR__CLAMP((int32_t)(logf(BR__MAX(z0, zn)) * scale + bias), 0, BR__CZ - 1);
            r[5] = BR__CLAMP((int32_t)(logf(BR__MAX(z1, zn)) * scale + bias), 0, BR__CZ - 1);
            int32_t x0 = 0, x1 = BR__CX - 1, y0 = 0, y1 = BR__CY - 1;
            if (z0 > zn && cm->proj.m[15] == 0) {
                // the sphere's screen box from its view-space box corners
                float minx = 1e30f, maxx = -1e30f, miny = 1e30f, maxy = -1e30f;
                for (int c = 0; c < 8; c++) {
                    br_v3 q = br__v3(s.x + ((c & 1) ? s.w : -s.w), s.y + ((c & 2) ? s.w : -s.w), -(c & 4 ? z1 : z0));
                    float const *P = cm->proj.m;
                    float cx = P[0] * q.x + P[8] * q.z, cy = P[5] * q.y + P[9] * q.z, cw = -q.z;
                    float nx = cx / cw, ny = cy / cw;
                    minx = BR__MIN(minx, nx); maxx = BR__MAX(maxx, nx); miny = BR__MIN(miny, ny); maxy = BR__MAX(maxy, ny);
                }
                if (maxx < -1 || minx > 1 || maxy < -1 || miny > 1) { r[0] = 1; r[1] = 0; continue; }
                x0 = BR__CLAMP((int32_t)floorf((minx * 0.5f + 0.5f) * (float)cm->w / tx), 0, BR__CX - 1);
                x1 = BR__CLAMP((int32_t)floorf((maxx * 0.5f + 0.5f) * (float)cm->w / tx), 0, BR__CX - 1);
                y0 = BR__CLAMP((int32_t)floorf((miny * 0.5f + 0.5f) * (float)cm->h / ty), 0, BR__CY - 1);
                y1 = BR__CLAMP((int32_t)floorf((maxy * 0.5f + 0.5f) * (float)cm->h / ty), 0, BR__CY - 1);
            }
            r[0] = x0; r[1] = x1; r[2] = y0; r[3] = y1;
        }
        memset(cl, 0, (size_t)ncl * 8);
        // each cluster's view-space box, for a sphere test per cluster
        // (perspective; an orthographic view keeps the screen-box test)
        b32 persp = cm->proj.m[15] == 0;
        float zs[BR__CZ + 1], xs[BR__CX + 1], ys[BR__CY + 1];
        for (int32_t k = 0; k <= BR__CZ; k++) zs[k] = expf(((float)k - bias) / scale);
        for (int32_t k = 0; k <= BR__CX; k++) xs[k] = (BR__MIN((float)k * tx, (float)cm->w) / (float)cm->w * 2 - 1) / cm->proj.m[0];
        for (int32_t k = 0; k <= BR__CY; k++) ys[k] = (BR__MIN((float)k * ty, (float)cm->h) / (float)cm->h * 2 - 1) / cm->proj.m[5];
        // one pass: (cluster, light) pairs, the sphere tested against each
        // cluster's box with the slice and row terms hoisted; then counted
        // into place by cluster
        iz cand = 0;
        for (int32_t i = 0; i < nl; i++) {
            int32_t *r = rng + 6 * i;
            if (r[0] <= r[1]) cand += (iz)(r[1] - r[0] + 1) * (r[3] - r[2] + 1) * (r[5] - r[4] + 1);
        }
        uint32_t *pc = BR__NEW(sa, uint32_t, cand + 1), *pl2 = BR__NEW(sa, uint32_t, cand + 1);
        iz np = 0;
        for (int32_t i = 0; i < nl && pc && pl2; i++) {
            int32_t *r = rng + 6 * i;
            if (r[0] > r[1]) continue;
            br_v4 s = sph[i];
            float r2 = s.w * s.w;
            for (int32_t z = r[4]; z <= r[5]; z++) {
                float z0 = zs[z], z1 = zs[z + 1];
                float dz = BR__MAX(BR__MAX(z0 - s.z, s.z - z1), 0.0f), dz2 = dz * dz;
                if (persp && dz2 > r2) continue;
                for (int32_t y = r[2]; y <= r[3]; y++) {
                    float dyz = dz2;
                    if (persp) {
                        float yl = BR__MIN(ys[y] * z0, ys[y] * z1), yh = BR__MAX(ys[y + 1] * z0, ys[y + 1] * z1);
                        float dy = BR__MAX(BR__MAX(yl - s.y, s.y - yh), 0.0f);
                        dyz += dy * dy;
                        if (dyz > r2) continue;
                    }
                    for (int32_t x = r[0]; x <= r[1]; x++) {
                        if (persp) {
                            float xl = BR__MIN(xs[x] * z0, xs[x] * z1), xh = BR__MAX(xs[x + 1] * z0, xs[x + 1] * z1);
                            float dx = BR__MAX(BR__MAX(xl - s.x, s.x - xh), 0.0f);
                            if (dyz + dx * dx > r2) continue;
                        }
                        int32_t c = (z * BR__CY + y) * BR__CX + x;
                        pc[np] = (uint32_t)c;
                        pl2[np++] = (uint32_t)i;
                        cl[2 * c + 1]++;
                    }
                }
            }
        }
        uint32_t sum = 0;
        for (int32_t c = 0; c < ncl; c++) {
            cl[2 * c] = sum;
            sum += cl[2 * c + 1];
            cl[2 * c + 1] = 0;
        }
        nidx = (int32_t)sum;
        *out_idx = BR__NEW(sa, uint32_t, nidx + 1);
        if (!*out_idx) { memset(cl, 0, (size_t)ncl * 8); nidx = 0; }
        else for (iz k = 0; k < np; k++) { uint32_t c = pc[k]; out_idx[0][cl[2 * c] + cl[2 * c + 1]++] = pl2[k]; }
    }
    *out_l = gl;
    *out_nl = gl ? nl : 0;
    *out_cl = cl;
    *out_nidx = nidx;
}

// The sun's cascades: splits between the camera's near and the shadow
// distance (log and uniform mixed), each slice's bounding sphere (its size
// does not change as the camera turns), its centre snapped to whole
// texels in the light's view, so standing shadows stand still.
static void br__cascades(br__view *v, br__cammats const *cm, br_v3 L, br_v3 slo, br_v3 shi,
                         int32_t nc, int32_t size, br__ubo *u, br_m4 *vps)
{
    br_camera c = br__cam_fill(v->cam);
    br_v3 sc = br__mul(br__add(slo, shi), 0.5f);
    float srad = br__len(br__sub(shi, slo)) * 0.5f + 0.01f;
    float D = v->d.shadow_distance;
    if (D <= 0) {
        // to the far side of the scene as seen from the eye
        D = br__len(br__sub(sc, cm->eye)) + srad;
        D = BR__CLAMP(D, 1.0f, 2000.0f);
    }
    float n = BR__MAX(cm->near, D / 2000);
    if (c.ortho > 0) n = 0.01f;
    br_v3 f = cm->fwd, up = br__norm(br__cross(br__norm(br__cross(f, c.up)), f)), rt = br__norm(br__cross(f, up));
    float ty = tanf(c.fov * 0.5f), tx = ty * cm->aspect;
    float prev = n;
    for (int32_t i = 0; i < 4; i++) u->splits[i] = 1e30f;
    for (int32_t k = 0; k < nc; k++) {
        float t = (float)(k + 1) / (float)nc;
        float sl = n * powf(D / n, t), su = n + (D - n) * t;
        float split = 0.8f * sl + 0.2f * su;
        if (k == nc - 1) split = D;
        u->splits[k] = split;
        // the slice's corners, then its bounding sphere
        br_v3 pts[8];
        for (int cnr = 0; cnr < 8; cnr++) {
            float z = (cnr & 4) ? split : prev;
            float hx = c.ortho > 0 ? c.ortho * 0.5f * cm->aspect : z * tx, hy = c.ortho > 0 ? c.ortho * 0.5f : z * ty;
            pts[cnr] = br__add(br__add(br__add(cm->eye, br__mul(f, z)), br__mul(rt, (cnr & 1) ? hx : -hx)), br__mul(up, (cnr & 2) ? hy : -hy));
        }
        br_v3 ctr = br__v3(0, 0, 0);
        for (int i = 0; i < 8; i++) ctr = br__add(ctr, pts[i]);
        ctr = br__mul(ctr, 1.0f / 8);
        float r = 0;
        for (int i = 0; i < 8; i++) r = BR__MAX(r, br__len(br__sub(pts[i], ctr)));
        r = ceilf(r * 16) / 16;
        // no bigger than the scene needs
        r = BR__MIN(r, srad * 1.02f + 0.01f);
        // snap the centre to whole texels across the light
        float texel = 2 * r / (float)size;
        br_v3 lz = br__mul(L, -1), lx = br__norm(br__cross(fabsf(lz.y) < 0.99f ? br__v3(0, 1, 0) : br__v3(1, 0, 0), lz));
        br_v3 ly = br__cross(lz, lx);
        float a = br__dot(ctr, lx), b = br__dot(ctr, ly);
        ctr = br__add(ctr, br__add(br__mul(lx, floorf(a / texel) * texel - a), br__mul(ly, floorf(b / texel) * texel - b)));
        float back = br__len(br__sub(ctr, sc)) + srad + r;
        br_v3 eye = br__add(ctr, br__mul(L, back));
        br_m4 lv = br__lookat(eye, ctr, br__cross(lx, lz));
        br_m4 lp = br__ortho01(-r, r, -r, r, 0, back + r + srad);
        vps[k] = br_m4_mul(lp, lv);
        u->texel[k] = texel;
        memcpy(u->shadow[k], vps[k].m, 64);
        prev = split;
    }
    u->shadowp[0] = 1.0f / (float)size;
    u->shadowp[1] = (float)nc;
    u->shadowp[2] = 1.0f;
}

// ---- Uploads ------------------------------------------------------------

// Replaces a stream buffer's contents (orphaning the old storage, so the
// GPU may still read last frame's while this one is written).
static void br__stream(br_engine *e, unsigned buf, iz *cap, void const *data, iz bytes)
{
    br__glf *f = &e->gl->f;
    iz want = BR__MAX(bytes, 64);
    if (want > *cap) *cap = want + want / 2;
    f->NamedBufferData(buf, (ptrdiff_t)*cap, 0, BR__GL_STREAM_DRAW);
    if (bytes > 0) f->NamedBufferSubData(buf, 0, (ptrdiff_t)bytes, data);
}

static uint32_t br__texref(br_engine *e, br_tex t)
{
    int32_t s = t.id ? br__slot(&e->texs, t.id) : -1;
    if (s < 0) return 0;
    br__tex *x = &e->texv[s];
    return 1u << 31 | (uint32_t)x->srgb << 20 | (uint32_t)x->cls << 16 | (uint32_t)x->layer;
}

static void br__upload_mats(br_engine *e)
{
    br__gl *g = e->gl;
    br_mark mk = br_save(&g->scratch);
    int32_t n = e->mats.hi + 1;
    br__gmat *m = BR__NEW(&g->scratch, br__gmat, n);
    if (!m) return;
    for (int32_t s = 0; s < n; s++) {
        br_matdesc d = (s && (e->mats.gen[s] & 1)) ? e->matv[s].d : br_mat_defaults();
        br__gmat *o = &m[s];
        o->color[0] = d.color.x; o->color[1] = d.color.y; o->color[2] = d.color.z; o->color[3] = d.color.w;
        o->emissive[0] = d.emissive.x * d.emissive_strength;
        o->emissive[1] = d.emissive.y * d.emissive_strength;
        o->emissive[2] = d.emissive.z * d.emissive_strength;
        o->emissive[3] = d.alpha_cutoff;
        o->pbr[0] = BR__CLAMP(d.metallic, 0.0f, 1.0f);
        o->pbr[1] = BR__CLAMP(d.roughness, 0.0f, 1.0f);
        o->pbr[2] = BR__CLAMP(d.reflectance, 0.0f, 1.0f);
        o->pbr[3] = d.normal_scale;
        o->misc[0] = d.occlusion_strength;
        o->misc[1] = d.tile > 0 ? d.tile : 1;
        o->misc[2] = d.line_width > 0 ? d.line_width : 1.5f;
        uint32_t fl = (uint32_t)d.flags;
        memcpy(&o->misc[3], &fl, 4);
        o->tex[0] = br__texref(e, d.color_tex);
        o->tex[1] = br__texref(e, d.mr_tex);
        o->tex[2] = br__texref(e, d.normal_tex);
        o->tex[3] = br__texref(e, d.occlusion_tex);
        o->tex2[0] = br__texref(e, d.emissive_tex);
        o->tex2[1] = fl;
        memcpy(o->params, d.params, sizeof o->params);
    }
    if (BR__ES) br__es_put(&g->f, g->scene_tex, g->mat_base, n * 8, m);
    else g->f.NamedBufferSubData(g->mats, 0, (ptrdiff_t)n * (ptrdiff_t)sizeof(br__gmat), m);
    br_reset(&g->scratch, mk);
    e->mats_dirty = 0;
}

static void br__fill_sky(br_engine *e, br__ubo *u)
{
    u->sky_zen[0] = e->sky_zen.x; u->sky_zen[1] = e->sky_zen.y; u->sky_zen[2] = e->sky_zen.z;
    u->sky_hor[0] = e->sky_hor.x; u->sky_hor[1] = e->sky_hor.y; u->sky_hor[2] = e->sky_hor.z;
    u->sky_gnd[0] = e->sky_gnd.x; u->sky_gnd[1] = e->sky_gnd.y; u->sky_gnd[2] = e->sky_gnd.z;
    for (int i = 0; i < 9; i++) for (int k = 0; k < 3; k++) u->sh[i][k] = e->sh[i][k];
}

// The environment cube and its prefiltered levels, when it changed.
static void br__fullscreen(br_engine *e, unsigned p);

// A picture environment's pixels to the GPU (they are there only while
// br_env_set or br_gpu_restore runs; the bake may come later).
static void br__env_upload(br_engine *e)
{
    br__gl *g = e->gl;
    br__glf *f = &g->f;
    if (e->env.kind == BR_ENV_IMAGE && e->env.pixels) {
        // the picture at its own resolution, with mips: the bake reads it
        // at the cube's density, the background (BR_SKY) at the screen's.
        // RGBA, since RGB16F need not be renderable and mips are made by
        // rendering; 8 bytes a texel and a third more for the mips (a 4k
        // by 2k picture: 85 MiB)
        int32_t lv = 1;
        while ((e->env.width >> lv) > 0 && (e->env.height >> lv) > 0) lv++;
        iz bytes = (iz)e->env.width * e->env.height * 8 * 4 / 3;
        if (g->envimg && (g->envimg_w != e->env.width || g->envimg_h != e->env.height)) {
            f->DeleteTextures(1, &g->envimg);
            g->envimg = 0;
            g->bytes -= (iz)g->envimg_w * g->envimg_h * 8 * 4 / 3;
        }
        if (!g->envimg) {
            f->CreateTextures(BR__GL_TEXTURE_2D, 1, &g->envimg);
            f->TextureStorage2D(g->envimg, lv, BR__GL_RGBA16F, e->env.width, e->env.height);
            g->bytes += bytes;
            f->TextureParameteri(g->envimg, BR__GL_TEXTURE_MIN_FILTER, BR__GL_LINEAR_MIPMAP_LINEAR);
            f->TextureParameteri(g->envimg, BR__GL_TEXTURE_MAG_FILTER, BR__GL_LINEAR);
            f->TextureParameteri(g->envimg, BR__GL_TEXTURE_WRAP_S, BR__GL_REPEAT);
            f->TextureParameteri(g->envimg, BR__GL_TEXTURE_WRAP_T, BR__GL_CLAMP_TO_EDGE);
            g->envimg_w = e->env.width;
            g->envimg_h = e->env.height;
        }
        f->PixelStorei(BR__GL_UNPACK_ALIGNMENT, 4);
        if (BR__ES) {
            // GLES3 takes no RGB data into an RGBA texture: strips of rows
            // made RGBA in the frame scratch
            int32_t W = e->env.width, rows = BR__MAX(1, (int32_t)(((iz)1 << 21) / ((iz)W * 16)));
            br_mark mk = br_save(&g->scratch);
            float *strip = BR__NEW(&g->scratch, float, (iz)W * rows * 4);
            for (int32_t y = 0; strip && y < e->env.height; y += rows) {
                int32_t n = BR__MIN(rows, e->env.height - y);
                float const *src = e->env.pixels + (iz)y * W * 3;
                for (iz i = 0; i < (iz)W * n; i++) {
                    strip[i * 4] = src[i * 3];
                    strip[i * 4 + 1] = src[i * 3 + 1];
                    strip[i * 4 + 2] = src[i * 3 + 2];
                    strip[i * 4 + 3] = 1;
                }
                f->TextureSubImage2D(g->envimg, 0, 0, y, W, n, BR__GL_RGBA, BR__GL_FLOAT, strip);
            }
            br_reset(&g->scratch, mk);
        } else {
            f->TextureSubImage2D(g->envimg, 0, 0, 0, e->env.width, e->env.height, BR__GL_RGB, BR__GL_FLOAT, e->env.pixels);
        }
        f->GenerateTextureMipmap(g->envimg);
    }
}

static void br__bake_env(br_engine *e)
{
    br__gl *g = e->gl;
    br__glf *f = &g->f;
    unsigned pe = br__prog(e, BR__P_ENV, 0);
    if (!pe) { e->env_dirty = 0; return; }
    b32 image = e->env.kind == BR_ENV_IMAGE && g->envimg;
    br__ubo u;
    memset(&u, 0, sizeof u);
    br__fill_sky(e, &u);
    br__stream(e, g->ubo, &(iz){0}, &u, (iz)sizeof u);
    f->BindBufferBase(BR__GL_UNIFORM_BUFFER, 0, g->ubo);
    if (BR__ES) f->BindBufferBase(BR__GL_UNIFORM_BUFFER, 1, g->smats_buf);   // (std140 blocks are always active)
    f->UseProgram(pe);
    f->ProgramUniform1i(pe, br__loc(e, pe, "u_image"), image);
    f->ProgramUniform1f(pe, br__loc(e, pe, "u_rot"), e->env.rotation);
    f->ProgramUniform1f(pe, br__loc(e, pe, "u_intensity"), e->env.intensity > 0 ? e->env.intensity : 1);
    f->ProgramUniform1f(pe, br__loc(e, pe, "u_srcsize"), 128);
    f->BindTextureUnit(2, image ? g->envimg : g->dummy_ao);
    int lmode = br__loc(e, pe, "u_mode"), lsize = br__loc(e, pe, "u_size"), lr = br__loc(e, pe, "u_rough");
    if (BR__ES) {
        // drawn: each face of each level a target of its own
        int lface = br__loc(e, pe, "u_face");
        f->BindFramebuffer(BR__GL_FRAMEBUFFER, g->bake_fbo);
        f->BindVertexArray(g->vao);
        f->Disable(BR__GL_DEPTH_TEST);
        f->Disable(BR__GL_BLEND);
        f->Disable(BR__GL_CULL_FACE);
        f->Disable(BR__GL_SCISSOR_TEST);
        f->ColorMask(1, 1, 1, 1);
        f->BindTextureUnit(1, 0);   // (not the cube being drawn)
        for (int l = 0; l < 6; l++) {
            int sz = 128 >> l;
            if (l == 1) {
                f->GenerateTextureMipmap(g->envsrc);
                f->BindTextureUnit(1, g->envsrc);
            }
            f->ProgramUniform1i(pe, lmode, l > 0);
            f->ProgramUniform1i(pe, lsize, sz);
            f->ProgramUniform1f(pe, lr, (float)l / 5);
            f->Viewport(0, 0, sz, sz);
            for (int pass = 0; pass < (l ? 1 : 2); pass++)
                for (int face = 0; face < 6; face++) {
                    f->NamedFramebufferTextureLayer(g->bake_fbo, BR__GL_COLOR_ATTACHMENT0, pass || l ? g->envspec : g->envsrc, l, face);
                    f->ProgramUniform1i(pe, lface, face);
                    br__fullscreen(e, pe);
                }
        }
        unsigned pd = g->dfg_done ? 0 : br__prog(e, BR__P_DFG, 0);
        if (pd) {
            g->dfg_done = 1;
            f->NamedFramebufferTexture(g->bake_fbo, BR__GL_COLOR_ATTACHMENT0, g->dfg, 0);
            f->Viewport(0, 0, 64, 64);
            br__fullscreen(e, pd);
        }
        f->NamedFramebufferTexture(g->bake_fbo, BR__GL_COLOR_ATTACHMENT0, 0, 0);
        f->BindFramebuffer(BR__GL_FRAMEBUFFER, 0);
        f->BindVertexArray(0);
        br__glcheck(e, "environment bake");
        e->env_dirty = 0;
        return;
    }
    // level 0 of the source, its mips, level 0 of the specular cube
    for (int pass = 0; pass < 2; pass++) {
        unsigned dst = pass ? g->envspec : g->envsrc;
        f->BindImageTexture(0, dst, 0, 1, 0, BR__GL_WRITE_ONLY, BR__GL_RGBA16F);
        f->ProgramUniform1i(pe, lmode, 0);
        f->ProgramUniform1i(pe, lsize, 128);
        f->DispatchCompute(16, 16, 6);
        f->MemoryBarrier((unsigned)BR__GL_ALL_BARRIER_BITS);
    }
    f->GenerateTextureMipmap(g->envsrc);
    f->BindTextureUnit(1, g->envsrc);
    for (int l = 1; l < 6; l++) {
        int s = 128 >> l;
        f->BindImageTexture(0, g->envspec, l, 1, 0, BR__GL_WRITE_ONLY, BR__GL_RGBA16F);
        f->ProgramUniform1i(pe, lmode, 1);
        f->ProgramUniform1i(pe, lsize, s);
        f->ProgramUniform1f(pe, lr, (float)l / 5);
        f->DispatchCompute((unsigned)(s + 7) / 8, (unsigned)(s + 7) / 8, 6);
    }
    f->MemoryBarrier((unsigned)BR__GL_ALL_BARRIER_BITS);
    // the DFG table, once
    unsigned pd = g->dfg_done ? 0 : br__prog(e, BR__P_DFG, 0);
    if (pd) {
        g->dfg_done = 1;
        f->UseProgram(pd);
        f->BindImageTexture(0, g->dfg, 0, 0, 0, BR__GL_WRITE_ONLY, BR__GL_RG16F);
        f->DispatchCompute(8, 8, 1);
        f->MemoryBarrier((unsigned)BR__GL_ALL_BARRIER_BITS);
    }
    br__glcheck(e, "environment bake");
    e->env_dirty = 0;
}

static void br__gl_bake_now(br_engine *e)
{
    br__bake_env(e);
    e->gl->f.BindBufferBase(BR__GL_UNIFORM_BUFFER, 0, 0);
    e->gl->f.UseProgram(0);
}

static void br__gl_env_set(br_engine *e)
{
    br__env_upload(e);
    for (int32_t i = 0; i < e->gl->nprogs; i++)
        if (e->gl->progs[i].key == (uint64_t)BR__P_ENV && !e->gl->progs[i].pend) br__gl_bake_now(e);
}

// ---- Drawing ------------------------------------------------------------

static void br__mark(br_engine *e, br__vgl *g, int32_t k)
{
    if (!BR__ES) e->gl->f.QueryCounter(g->q[g->frame & 3][k], BR__GL_TIMESTAMP);
}

// Reversed depth, zero to one (on), or back to GL's default (off); the
// GLES3 profile without EXT_clip_control maps depth in its vertex shaders.
static void br__clipctl(br_engine *e, b32 on)
{
    if (!e->gl->noclip) e->gl->f.ClipControl(BR__GL_LOWER_LEFT, on ? BR__GL_ZERO_TO_ONE : BR__GL_NEGATIVE_ONE_TO_ONE);
}

// The scene's data for the shaders: storage buffers (GL 4.5), or the
// GLES3 profile's textures and shadow-matrix uniform block.
static void br__bind_data(br_engine *e)
{
    br__gl *G = e->gl;
    br__glf *f = &G->f;
    f->BindBufferBase(BR__GL_UNIFORM_BUFFER, 0, G->ubo);
    if (BR__ES) {
        f->BindBufferBase(BR__GL_UNIFORM_BUFFER, 1, G->smats_buf);
        f->BindTextureUnit(16, G->scene_tex);
        f->BindTextureUnit(17, G->frame_tex);
        f->BindTextureUnit(18, G->line_tex ? G->line_tex : G->frame_tex);
        f->BindTextureUnit(19, G->vtx_tex);
        return;
    }
    f->BindBuffer(BR__GL_DRAW_INDIRECT_BUFFER, G->stream_cmds);
    unsigned ss[9] = {0, G->inst, G->mats, G->lights_buf, G->clusters_buf, G->lidx_buf, G->vbo, G->ibo, G->smats_buf};
    for (unsigned k = 1; k < 9; k++) f->BindBufferBase(BR__GL_SHADER_STORAGE_BUFFER, k, ss[k]);
}

static void br__readtimes(br_engine *e, br__view *v)
{
    br__vgl *g = v->g;
    if (BR__ES) return;
    int32_t s = (int32_t)((g->frame + 1) & 3);   // three frames old
    if (!g->qused[s]) return;
    int avail = 0;
    e->gl->f.GetQueryObjectiv(g->q[s][BR_NPASSES], BR__GL_QUERY_RESULT_AVAILABLE, &avail);
    if (!avail) return;
    uint64_t t[BR_NPASSES + 1];
    for (int k = 0; k <= BR_NPASSES; k++) e->gl->f.GetQueryObjectui64v(g->q[s][k], BR__GL_QUERY_RESULT, &t[k]);
    v->st.gpu_total_ms = (double)(t[BR_NPASSES] - t[0]) * 1e-6;
    for (int k = 0; k < BR_NPASSES; k++) v->st.gpu_ms[k] = (double)(t[k + 1] - t[k]) * 1e-6;
    g->qused[s] = 0;
}

// lines: 0 meshes only, 1 meshes and lines, 2 lines only.
static void br__draw_batches(br_engine *e, br__lists const *L, int32_t b0, int32_t b1, int32_t kind, int32_t alpha_lo,
                             int32_t alpha_hi, int32_t lines_too, int64_t *tris, int32_t *calls)
{
    br__glf *f = &e->gl->f;
    for (int32_t b = b0; b < b1; b++) {
        br__batch const *bt = &L->batches[b];
        int32_t alpha = (bt->pipe >> 7) & 3;
        if (alpha < alpha_lo || alpha > alpha_hi) continue;
        b32 lines = (bt->pipe & 2) != 0;
        if (lines ? !lines_too : lines_too == 2) continue;
        int32_t pk = lines ? BR__P_LINE : kind == BR__P_MESH && e->gl->nowait ? BR__P_PREVIEW : kind;
        int32_t pp = kind == BR__P_OUTLINE ? (bt->pipe & 1) : (kind == BR__P_MESH ? bt->pipe : (bt->pipe & ~2));
        if (kind != BR__P_MESH && alpha == 2) pp = pp & ~(3 << 7);
        unsigned p = br__prog(e, pk, lines ? 0 : pp);
        if (!p) continue;
        f->UseProgram(p);
        if (kind == BR__P_MESH && !lines) f->ProgramUniform1i(p, br__loc(e, p, "u_blend"), alpha == 2);
        if (pk == BR__P_PREVIEW) f->ProgramUniform1i(p, br__loc(e, p, "u_mask"), alpha == 1);
        if (bt->pipe & 1) f->Disable(BR__GL_CULL_FACE);
        else if (kind == BR__P_MESH || kind == BR__P_DEPTH) f->Enable(BR__GL_CULL_FACE);
        if (BR__ES && e->gl->multidraw) {
            // WEBGL_multi_draw: a call a batch; each draw's root is entry
            // gl_DrawID of the batch's part of the table after the slots
            int root = br__loc(e, p, "u_root");
            br__gl *G = e->gl;
            br_mark mk = br_save(&G->scratch);
            int *cnt = BR__NEW(&G->scratch, int, (iz)bt->count * 3);
            void const **off = BR__NEW(&G->scratch, void const *, bt->count);
            if (cnt && off) {
                int *inst = cnt + bt->count, *firsts = inst + bt->count;
                for (int32_t i = 0; i < bt->count; i++) {
                    br__cmd const *k = &L->cmds[bt->first + i];
                    cnt[i] = (int)k->count;
                    inst[i] = (int)k->instances;
                    firsts[i] = (int)k->first;
                    off[i] = (void const *)((uintptr_t)k->first * 4);
                }
                f->ProgramUniform1i(p, root, L->nslots + bt->first);
                if (lines) f->MultiDrawArraysInstanced(BR__GL_TRIANGLES, firsts, cnt, inst, bt->count);
                else f->MultiDrawElementsInstanced(BR__GL_TRIANGLES, cnt, BR__GL_UNSIGNED_INT, off, inst, bt->count);
                (*calls)++;
            }
            br_reset(&G->scratch, mk);
        } else if (BR__ES) {
            // no multi-draw, no base instance or vertex: a draw a command,
            // its root (its first node slot) a uniform
            int root = br__loc(e, p, "u_root");
            for (int32_t c = bt->first; c < bt->first + bt->count; c++) {
                br__cmd const *k = &L->cmds[c];
                f->ProgramUniform1i(p, root, (int)(lines ? k->base : k->baseinst));
                if (lines) f->DrawArraysInstanced(BR__GL_TRIANGLES, (int)k->first, (int)k->count, (int)k->instances);
                else f->DrawElementsInstanced(BR__GL_TRIANGLES, (int)k->count, BR__GL_UNSIGNED_INT,
                                              (void const *)((uintptr_t)k->first * 4), (int)k->instances);
            }
            *calls += bt->count;
        } else {
            if (lines) f->MultiDrawArraysIndirect(BR__GL_TRIANGLES, (void const *)((uintptr_t)bt->first * 20), bt->count, 20);
            else f->MultiDrawElementsIndirect(BR__GL_TRIANGLES, BR__GL_UNSIGNED_INT, (void const *)((uintptr_t)bt->first * 20), bt->count, 20);
            (*calls)++;
        }
        if (tris)
            for (int32_t c = bt->first; c < bt->first + bt->count; c++)
                *tris += (int64_t)L->cmds[c].count / 3 * L->cmds[c].instances;
    }
}

static void br__fullscreen(br_engine *e, unsigned p)
{
    e->gl->f.UseProgram(p);
    e->gl->f.DrawArrays(BR__GL_TRIANGLES, 0, 3);
}

static void br__hook(br_engine *e, br__view *v, int32_t hook, unsigned fbo, int32_t w, int32_t h, int32_t samples,
                     unsigned depth, br__cammats const *cm)
{
    if (!v->hook[hook]) return;
    br_passinfo pi;
    memset(&pi, 0, sizeof pi);
    pi.hook = hook;
    pi.framebuffer = fbo;
    pi.width = w;
    pi.height = h;
    pi.samples = samples;
    pi.depth_texture = depth;
    pi.view = cm->view;
    pi.proj = cm->proj;
    pi.camera = v->cam;
    pi.time = e->now;
    pi.refine_index = v->refine;
    br_view vh = {0};
    for (int32_t i = 1; i <= e->views.hi; i++) if (e->viewv[i] == v) vh.id = br__handle(&e->views, i);
    v->hook[hook](v->hookctx[hook], e, vh, &pi);
    // whatever the hook bound, brayer's bindings again
    br__gl *G = e->gl;
    br__glf *f = &G->f;
    f->BindVertexArray(G->vao);
    if (!BR__ES) f->VertexArrayVertexBuffer(G->vao, 1, G->stream_slots, 0, 4);
    br__bind_data(e);
    f->ColorMask(1, 1, 1, 1);
    f->Disable(BR__GL_SCISSOR_TEST);
    br__clipctl(e, 1);
}

// One cascade's casters: what it must redraw (nothing, a rectangle, all)
// and the casters to draw, sorted. Cascades are independent: one job each.
typedef struct {
    br_engine *e;
    br__vgl *g;
    br__ubo *u;
    br_m4 const *vps;
    uint32_t layers;
    br__ent *ents[4], *tmp[4];
    int32_t n[4];
    b32 *redraw;
} br__cascjob;

static void br__cascade_job(void *arg, int32_t c, int32_t w)
{
    (void)w;
    br__cascjob *J = (br__cascjob *)arg;
    br_engine *e = J->e;
    br__vgl *g = J->g;
    br__ubo *u = J->u;
    br_m4 const *vps = J->vps;
    uint32_t layers = J->layers;
    br__ent *ents = J->ents[c], *tmp = J->tmp[c];
    b32 *redraw = J->redraw;
    int32_t S = g->shadow_n;
    J->n[c] = 0;
        br_v4 cp[6];
        br__planes(&vps[c], cp);
        cp[4] = cp[5];   // sides and far: casters before the near plane still cast (depth clamp)
        // nothing moved or changed since it was drawn, and it is where it was: kept
        if (g->casc_valid[c] && g->casc_ver[c] == e->nupdates && g->casc_dver[c] == e->dver &&
            g->casc_mat[c] == e->mat_version && !memcmp(&g->casc_vp[c], &vps[c], sizeof vps[c])) {
            redraw[c] = 0;
            return;
        }
        int32_t n = 0;
        uint64_t h = 1469598103934665603ull;
        // casters under about a texel and a half are left out
        float tiny = u->texel[c] * 0.75f;
        // the texels covered by casters that moved since the cascade was drawn
        int32_t mr[4] = {S, S, -1, -1};
        int32_t bcls = 1;
        for (int32_t k = 0; k < e->ndrawable; k++) {
            if ((k & 63) == 0) {
                bcls = br__box_class(cp, 5, e->blo[k / 64], e->bhi[k / 64]);
                if (!bcls) { k += 63; continue; }
            }
            br__dhot const *dh = &e->dhot[k];
            if (!(dh->bits & BR__DH_CASTER) || !(dh->layers & layers)) continue;
            br_v3 ext = br__sub(dh->hi, dh->lo);
            if (ext.x < tiny && ext.y < tiny && ext.z < tiny) continue;
            if (bcls == 1 && !br__box_in(cp, 5, dh->lo, dh->hi)) continue;
            uint32_t i = dh->slot;
            ents[n].key = (uint64_t)(dh->pipe & ~2) << 48 | (uint64_t)dh->mesh << 32;
            ents[n].slot = i;
            ents[n].mesh = dh->mesh;
            n++;
            h = (h ^ (uint64_t)i) * 1099511628211ull;
            h = (h ^ (uint64_t)dh->mesh) * 1099511628211ull;
            if (dh->mver > g->casc_ver[c]) {
                for (int q = 0; q < 8; q++) {
                    br_v3 p = br__v3((q & 1) ? dh->hi.x : dh->lo.x, (q & 2) ? dh->hi.y : dh->lo.y, (q & 4) ? dh->hi.z : dh->lo.z);
                    br_v3 s3 = br_m4_point(&vps[c], p);
                    int32_t tx = (int32_t)floorf((s3.x * 0.5f + 0.5f) * (float)S), ty = (int32_t)floorf((s3.y * 0.5f + 0.5f) * (float)S);
                    mr[0] = BR__MIN(mr[0], tx); mr[1] = BR__MIN(mr[1], ty);
                    mr[2] = BR__MAX(mr[2], tx); mr[3] = BR__MAX(mr[3], ty);
                }
            }
        }
        b32 full = !g->casc_valid[c] || memcmp(&g->casc_vp[c], &vps[c], sizeof vps[c]) || g->casc_hash[c] != h ||
                   g->casc_mat[c] != e->mat_version;
        b32 moved = mr[2] >= mr[0];
        int32_t dr[4] = {0, 0, S, S};
        if (!full && moved) {
            // what they cover now and what they covered: cleared and drawn again
            int32_t const *lr = g->casc_rect[c];
            int32_t pad = 4;
            dr[0] = BR__MIN(mr[0], lr[2] >= lr[0] ? lr[0] : mr[0]) - pad;
            dr[1] = BR__MIN(mr[1], lr[3] >= lr[1] ? lr[1] : mr[1]) - pad;
            dr[2] = BR__MAX(mr[2], lr[2]) + pad + 1;
            dr[3] = BR__MAX(mr[3], lr[3]) + pad + 1;
            for (int q = 0; q < 4; q++) dr[q] = BR__CLAMP(dr[q], 0, S);
            if ((int64_t)(dr[2] - dr[0]) * (dr[3] - dr[1]) > (int64_t)S * S / 2) full = 1, dr[0] = dr[1] = 0, dr[2] = dr[3] = S;
        }
        redraw[c] = full || moved;
        if (!redraw[c]) return;
        if (!full) {
            // only casters touching the dirty texels
            float x0 = (float)dr[0] / (float)S * 2 - 1, x1 = (float)dr[2] / (float)S * 2 - 1;
            float y0 = (float)dr[1] / (float)S * 2 - 1, y1 = (float)dr[3] / (float)S * 2 - 1;
            float const *M = vps[c].m;
            br_v4 rp[4];
            rp[0] = br__v4(M[0] - x0 * M[3], M[4] - x0 * M[7], M[8] - x0 * M[11], M[12] - x0 * M[15]);
            rp[1] = br__v4(x1 * M[3] - M[0], x1 * M[7] - M[4], x1 * M[11] - M[8], x1 * M[15] - M[12]);
            rp[2] = br__v4(M[1] - y0 * M[3], M[5] - y0 * M[7], M[9] - y0 * M[11], M[13] - y0 * M[15]);
            rp[3] = br__v4(y1 * M[3] - M[1], y1 * M[7] - M[5], y1 * M[11] - M[9], y1 * M[15] - M[13]);
            int32_t m2 = 0;
            for (int32_t k = 0; k < n; k++) {
                int32_t i = (int32_t)ents[k].slot;
                if (br__box_in(rp, 4, e->wlo[i], e->whi[i])) ents[m2++] = ents[k];
            }
            n = m2;
        }
        memcpy(g->casc_draw[c], dr, sizeof dr);
        br__group(ents, tmp, n);
        J->n[c] = n;
        g->casc_vp[c] = vps[c];
        g->casc_hash[c] = h;
        g->casc_ver[c] = e->nupdates;
        g->casc_mat[c] = e->mat_version;
        g->casc_dver[c] = e->dver;
        g->casc_valid[c] = 1;
        memcpy(g->casc_rect[c], mr, sizeof mr);
}

static int32_t br__gl_draw(br_engine *e, br__view *v)
{
    br__gl *G = e->gl;
    br__glf *f = &G->f;
    double t0 = br__ms(e);
    b32 rebuilt = !v->g || !v->g->built;
    if (!br__targets(e, v)) return 0;
    br__vgl *g = v->g;
    if (!rebuilt && g->frame == 0 && !v->ever) rebuilt = 1;
    br__cam_step(e, v);
    if (e->topo_dirty || e->drawable_dirty || e->any_dirty) br__world_update(e);
    uint32_t feat = g->feat;
    b32 changed = rebuilt || !v->ever || v->drawn_version != e->version || memcmp(&v->drawn_cam, &v->cam, sizeof v->cam);
    int32_t rf = v->d.refine_frames > 0 ? v->d.refine_frames : 16;
    if (changed) v->refine = 0;
    else if ((feat & BR_REFINE) && v->refine < rf) v->refine++;
    else {
        v->st.frames_skipped++;
        return 0;
    }
    br__readtimes(e, v);
    br_arena *sa = &G->scratch;
    br_mark mk = br_save(sa);
    // what changed in the scene, to the GPU
    if (e->ginst_hi >= e->ginst_lo) {
        if (BR__ES) br__es_put(f, G->scene_tex, e->ginst_lo * 4, (e->ginst_hi - e->ginst_lo + 1) * 4, e->ginst + e->ginst_lo);
        else f->NamedBufferSubData(G->inst, (ptrdiff_t)e->ginst_lo * 64, (ptrdiff_t)(e->ginst_hi - e->ginst_lo + 1) * 64, e->ginst + e->ginst_lo);
        e->ginst_lo = e->d.max_nodes;
        e->ginst_hi = 0;
    }
    if (e->mats_dirty) br__upload_mats(e);
    if (e->env_dirty && !G->nowait) br__bake_env(e);   // (a preview does without)
    // the camera, jittered while refining
    float jx = 0, jy = 0;
    if (v->refine > 0) {
        jx = br__halton(v->refine, 2) - 0.5f;
        jy = br__halton(v->refine, 3) - 0.5f;
    }
    br__cammats cm = br__cammat(v, g->rw, g->rh, jx, jy);
    br__ubo *u = BR__NEW(sa, br__ubo, 1);
    int32_t cap = 6 * e->ndrawable + 16;
    br__lists L;
    L.cmds = BR__NEW(sa, br__cmd, cap);
    L.slots = BR__NEW(sa, uint32_t, cap);
    L.batches = BR__NEW(sa, br__batch, cap);
    L.ncmds = L.nslots = L.nbatches = 0;
    L.cap = cap;
    br__ent *ents = BR__NEW(sa, br__ent, e->ndrawable + 1), *tmp = BR__NEW(sa, br__ent, e->ndrawable + 1);
    if (!u || !L.cmds || !L.slots || !L.batches || !ents || !tmp) {
        br_reset(sa, mk);
        br__diag(e, BR_D_OOM, "br_draw: frame scratch too small");
        return 0;
    }
    memcpy(u->vp, cm.vp.m, 64);
    memcpy(u->view, cm.view.m, 64);
    memcpy(u->proj, cm.proj.m, 64);
    memcpy(u->ivp, cm.ivp.m, 64);
    u->eye[0] = cm.eye.x; u->eye[1] = cm.eye.y; u->eye[2] = cm.eye.z; u->eye[3] = (float)e->now;
    u->fwd[0] = cm.fwd.x; u->fwd[1] = cm.fwd.y; u->fwd[2] = cm.fwd.z;
    u->viewport[0] = (float)g->rw; u->viewport[1] = (float)g->rh; u->viewport[2] = 1.0f / (float)g->rw; u->viewport[3] = 1.0f / (float)g->rh;
    float expo = v->d.exposure > 0 ? v->d.exposure : 1;
    u->env[0] = 5;
    u->env[2] = expo;
    u->env[3] = v->d.ao_strength > 0 ? BR__MIN(v->d.ao_strength, 1.0f) : 0.8f;
    u->misc[0] = (float)BR__CLAMP(v->d.tonemap, 0, 2);
    u->misc[1] = g->post ? 0.0f : 1.0f;
    u->misc[2] = (float)v->refine;
    u->misc[3] = (feat & BR_AO) ? 1.0f : 0.0f;
    u->jitter[0] = (float)(v->refine * 7 % 61);
    u->jitter[1] = (float)(v->refine * 13 % 59);
    if (feat & BR_FOG) {
        u->fog[0] = v->d.fog_density > 0 ? v->d.fog_density : 0.01f;
        u->fog[1] = v->d.fog_height;
        u->fog[2] = v->d.fog_falloff > 0 ? v->d.fog_falloff : 0.2f;
        u->fog[3] = 1;
        br_v3 fc = v->d.fog_color;
        if (fc.x == 0 && fc.y == 0 && fc.z == 0) fc = e->sky_hor;
        u->fog_color[0] = fc.x; u->fog_color[1] = fc.y; u->fog_color[2] = fc.z;
    }
    u->grid[0] = v->d.grid_step > 0 ? v->d.grid_step : 1;
    br_v4 gc = v->d.grid_color;
    if (gc.x == 0 && gc.y == 0 && gc.z == 0 && gc.w == 0) gc = br__v4(0.5f, 0.5f, 0.5f, 0.5f);
    memcpy(u->grid_color, &gc, 16);
    for (int i = 0; i < 3; i++) {
        br_v4 oc = v->d.outline_colors[i];
        if (oc.x == 0 && oc.y == 0 && oc.z == 0 && oc.w == 0)
            oc = i == 0 ? br__v4(1.0f, 0.55f, 0.05f, 1) : i == 1 ? br__v4(0.1f, 0.6f, 1.0f, 1) : br__v4(1, 0.1f, 0.1f, 1);
        memcpy(u->outline[i], &oc, 16);
    }
    u->outline_p[0] = v->d.outline_width > 0 ? v->d.outline_width : 2;
    u->bloom[0] = v->d.bloom > 0 ? v->d.bloom : 0.04f;
    u->grade[0] = 1 + v->d.grade_saturation;
    u->grade[1] = 1 + v->d.grade_contrast;
    u->grade[2] = BR__CLAMP(v->d.vignette, 0.0f, 1.0f);
    u->grade[3] = (v->d.grade_saturation != 0 || v->d.grade_contrast != 0 || v->d.vignette > 0 || v->d.grade_gain.x != 0 ||
                   v->d.grade_gain.y != 0 || v->d.grade_gain.z != 0) ? 1.0f : 0.0f;   // any grading at all
    br_v3 gg = v->d.grade_gain;
    b32 gain = gg.x != 0 || gg.y != 0 || gg.z != 0;
    u->gain[0] = gain ? gg.x : 1; u->gain[1] = gain ? gg.y : 1; u->gain[2] = gain ? gg.z : 1;
    u->bloom[1] = g->nbloom > 0 ? 1.0f / (float)g->nbloom : 1;
    br__fill_sky(e, u);
    // the lights
    br__glight *lights = 0;
    uint32_t *clusters = 0, *lidx = 0;
    int32_t nlights = 0, nlidx = 0, sun_shadow = 0;
    br__spotreq spots[BR__SPOTS];
    int32_t nspots = 0;
    br__lights(e, &cm, u, &lights, &nlights, &clusters, &lidx, &nlidx, &sun_shadow, (feat & BR_SHADOWS) != 0, spots, &nspots);
    u->shadowp[3] = 1.0f / (float)(4 * BR__SPOT_TILE);
    // what the camera sees
    br_v4 pl[6];
    br__planes(&cm.vp, pl);
    uint32_t layers = v->d.layers ? v->d.layers : ~0u;
    int32_t mb0, mb1;
    double tc0 = br__ms(e);
    int32_t nvis = br__cull(e, &L, pl, 6, layers, cm.eye, cm.fwd, ents, tmp, &mb0, &mb1, v->d.min_pixels, &cm);
    double tc1 = br__ms(e);
    // the scene's bounds, for the shadows' reach
    br_v3 slo = br__v3(1e30f, 1e30f, 1e30f), shi = br__v3(-1e30f, -1e30f, -1e30f);
    for (int32_t k = 0; k < e->ndrawable; k++) {
        br__dhot const *dh = &e->dhot[k];
        if ((dh->bits & BR__DH_HIDDEN) || !(dh->layers & layers)) continue;
        slo = br__vmin(slo, dh->lo);
        shi = br__vmax(shi, dh->hi);
    }
    // shadows: each cascade's casters; a cascade whose casters and place
    // are as when it was last drawn is not drawn again
    int32_t nc = 0, cb0[4] = {0}, cb1[4] = {0};
    b32 redraw[4] = {0};
    br_m4 vps[4];
    if ((feat & BR_SHADOWS) && sun_shadow && slo.x <= shi.x) {
        nc = g->shadow_c;
        br_v3 L3 = br__v3(u->sun_dir[0], u->sun_dir[1], u->sun_dir[2]);
        br__cascades(v, &cm, L3, slo, shi, nc, g->shadow_n, u, vps);
        u->sun_color[3] = 1;
        br__cascjob J;
        J.e = e; J.g = g; J.u = u; J.vps = vps; J.layers = layers; J.redraw = redraw;
        b32 room = 1;
        for (int32_t c = 0; c < nc; c++) {
            J.ents[c] = c ? BR__NEW(sa, br__ent, e->ndrawable + 1) : ents;
            J.tmp[c] = c ? BR__NEW(sa, br__ent, e->ndrawable + 1) : tmp;
            room = room && J.ents[c] && J.tmp[c];
        }
        if (room) {
            if (e->host.workers && e->host.workers->run && nc > 1 && e->ndrawable > 4096)
                e->host.workers->run(e->host.workers->ctx, nc, br__cascade_job, &J);
            else
                for (int32_t c = 0; c < nc; c++) br__cascade_job(&J, c, 0);
            for (int32_t c = 0; c < nc; c++)
                if (redraw[c]) br__batches(e, &L, J.ents[c], J.n[c], &cb0[c], &cb1[c]);
        }
    } else {
        u->sun_color[3] = 0;
    }
    // spot shadows: each tile's casters, redrawn only when its light or a
    // caster in it changed
    int32_t sb0[BR__SPOTS] = {0}, sb1[BR__SPOTS] = {0};
    b32 sredraw[BR__SPOTS] = {0};
    if (nspots && !g->spot_tex) {
        int32_t S = 4 * BR__SPOT_TILE;
        f->CreateTextures(BR__GL_TEXTURE_2D, 1, &g->spot_tex);
        f->TextureStorage2D(g->spot_tex, 1, BR__GL_DEPTH_COMPONENT32F, S, S);
        f->TextureParameteri(g->spot_tex, BR__GL_TEXTURE_MIN_FILTER, BR__GL_LINEAR);
        f->TextureParameteri(g->spot_tex, BR__GL_TEXTURE_MAG_FILTER, BR__GL_LINEAR);
        f->TextureParameteri(g->spot_tex, BR__GL_TEXTURE_WRAP_S, BR__GL_CLAMP_TO_EDGE);
        f->TextureParameteri(g->spot_tex, BR__GL_TEXTURE_WRAP_T, BR__GL_CLAMP_TO_EDGE);
        f->TextureParameteri(g->spot_tex, BR__GL_TEXTURE_COMPARE_MODE, BR__GL_COMPARE_REF_TO_TEXTURE);
        f->TextureParameteri(g->spot_tex, BR__GL_TEXTURE_COMPARE_FUNC, BR__GL_LEQUAL);
        f->CreateFramebuffers(1, &g->spot_fbo);
        f->NamedFramebufferTexture(g->spot_fbo, BR__GL_DEPTH_ATTACHMENT, g->spot_tex, 0);
        f->NamedFramebufferDrawBuffer(g->spot_fbo, 0);
        g->bytes += (int64_t)S * S * 4;
        memset(g->spot_light, 0, sizeof g->spot_light);
    }
    for (int32_t t = 0; t < nspots; t++) {
        br_v4 sp6[6];
        br__planes(&spots[t].lvp, sp6);
        int32_t n = 0;
        uint32_t maxver = 0;
        uint64_t h = 1469598103934665603ull;
        for (int32_t k = 0; k < e->ndrawable; k++) {
            br__dhot const *dh = &e->dhot[k];
            if (!(dh->bits & BR__DH_CASTER) || !(dh->layers & layers)) continue;
            if (!br__box_in(sp6, 6, dh->lo, dh->hi)) continue;
            ents[n].key = (uint64_t)(dh->pipe & ~2) << 48 | (uint64_t)dh->mesh << 32;
            ents[n].slot = dh->slot;
            ents[n].mesh = dh->mesh;
            n++;
            maxver = BR__MAX(maxver, dh->mver);
            h = (h ^ (uint64_t)dh->slot) * 1099511628211ull;
        }
        sredraw[t] = g->spot_light[t] != spots[t].light || memcmp(&g->spot_vp[t], &spots[t].lvp, sizeof(br_m4)) ||
                     g->spot_hash[t] != h || maxver > g->spot_ver[t] || g->spot_dver[t] != e->dver || g->spot_mat[t] != e->mat_version;
        if (!sredraw[t]) continue;
        br__group(ents, tmp, n);
        br__batches(e, &L, ents, n, &sb0[t], &sb1[t]);
        g->spot_light[t] = spots[t].light;
        g->spot_vp[t] = spots[t].lvp;
        g->spot_hash[t] = h;
        g->spot_ver[t] = e->nupdates;
        g->spot_dver[t] = e->dver;
        g->spot_mat[t] = e->mat_version;
    }
    double tc2 = br__ms(e);
    // outlined nodes in view
    int32_t ob0 = L.nbatches, ob1 = L.nbatches;
    if (feat & BR_OUTLINE) {
        int32_t n = 0;
        for (int32_t k = 0; k < e->ndrawable; k++) {
            br__dhot const *dh = &e->dhot[k];
            if ((dh->bits & (BR__DH_HIDDEN | BR__DH_LINES)) || !(dh->bits & BR__DH_OUTLINE) || !(dh->layers & layers)) continue;
            if (!br__box_in(pl, 6, dh->lo, dh->hi)) continue;
            ents[n].key = (uint64_t)(dh->pipe & 1) << 48 | (uint64_t)dh->mesh << 32;
            ents[n].slot = dh->slot;
            ents[n].mesh = dh->mesh;
            n++;
        }
        br__group(ents, tmp, n);
        br__batches(e, &L, ents, n, &ob0, &ob1);
    }
    // the frame's data to the GPU
    if (BR__ES) {
        // GLES3: the clusters, lights, light indices and node slots, one
        // after another, as texels of the frame texture (grown when they
        // outgrow it)
        int32_t ncl = BR__CX * BR__CY * BR__CZ / 2, lb = ncl, xb = lb + 5 * nlights, sb = xb + (nlidx + 3) / 4;
        // (with multi-draw, each command's root follows the slots)
        int32_t nroots = G->multidraw ? L.ncmds : 0;
        int32_t nt = sb + (L.nslots + nroots + 3) / 4;
        uint32_t *fd = BR__NEW(sa, uint32_t, 4 * (iz)nt);
        if (fd) {
            for (int32_t c = 0; c < nroots; c++)
                fd[4 * sb + L.nslots + c] = L.cmds[c].base + L.cmds[c].baseinst;   // (one is 0: lines use base)
            if (clusters) memcpy(fd, clusters, (size_t)ncl * 16);
            if (nlights) memcpy(fd + 4 * lb, lights, (size_t)nlights * 80);
            if (nlidx) memcpy(fd + 4 * xb, lidx, (size_t)nlidx * 4);
            if (L.nslots) memcpy(fd + 4 * sb, L.slots, (size_t)L.nslots * 4);
            int32_t rows = (nt + BR__TW - 1) / BR__TW;
            if (rows > G->frame_rows) {
                f->DeleteTextures(1, &G->frame_tex);
                G->bytes += (int64_t)(rows + rows / 2 - G->frame_rows) * BR__TW * 16;
                G->frame_rows = rows + rows / 2;
                G->frame_tex = br__es_dtex(f, G->frame_rows);
            }
            br__es_put(f, G->frame_tex, 0, nt, fd);
        }
        u->es[0] = (float)xb;
        u->es[1] = (float)lb;
        u->es[2] = (float)G->mat_base;
        u->es[3] = (float)sb;
    } else {
        br__stream(e, G->stream_slots, &G->cap_slots, L.slots, (iz)L.nslots * 4);
        br__stream(e, G->stream_cmds, &G->cap_cmds, L.cmds, (iz)L.ncmds * 20);
        br__stream(e, G->lights_buf, &G->cap_lights, lights, (iz)nlights * (iz)sizeof(br__glight));
        br__stream(e, G->clusters_buf, &G->cap_clusters, clusters, clusters ? (iz)BR__CX * BR__CY * BR__CZ * 8 : 0);
        br__stream(e, G->lidx_buf, &G->cap_lidx, lidx, (iz)nlidx * 4);
    }
    br__stream(e, G->ubo, &(iz){0}, u, (iz)sizeof *u);
    if (nspots) {
        float sm[BR__SPOTS][16];
        for (int32_t t = 0; t < nspots; t++) memcpy(sm[t], spots[t].lvp.m, 64);
        f->NamedBufferSubData(G->smats_buf, 0, (ptrdiff_t)nspots * 64, sm);
    }
    double tcpu = br__ms(e);

    // ---- GPU passes
    int64_t tris = 0;
    int32_t calls = 0;
    br__clipctl(e, 1);
    f->BindVertexArray(G->vao);
    if (!BR__ES) f->VertexArrayVertexBuffer(G->vao, 1, G->stream_slots, 0, 4);
    br__bind_data(e);
    for (int s = 0; s < 2; s++)
        for (int c = 0; c < 4; c++) f->BindTextureUnit((unsigned)(8 + 4 * (1 - s) + c), G->tarr[s][c] ? G->tarr[s][c] : G->dummy_arr);
    f->BindTextureUnit(1, G->envspec);
    f->BindTextureUnit(2, G->dfg);
    f->BindTextureUnit(3, G->dummy_ao);
    f->Disable(BR__GL_BLEND);
    f->Disable(BR__GL_FRAMEBUFFER_SRGB);
    f->ColorMask(1, 1, 1, 1);
    f->DepthMask(1);
    f->CullFace(BR__GL_BACK);
    br__mark(e, g, 0);
    int32_t nshadow = 0;
    if (nc) {
        f->Enable(BR__GL_DEPTH_TEST);
        f->DepthFunc(BR__GL_LESS);
        if (!G->noclamp) f->Enable(BR__GL_DEPTH_CLAMP);
        f->Enable(BR__GL_POLYGON_OFFSET_FILL);
        f->PolygonOffset(1.5f, 1.0f);
        f->Disable(BR__GL_CULL_FACE);
        f->ColorMask(0, 0, 0, 0);
        f->Viewport(0, 0, g->shadow_n, g->shadow_n);
        for (int32_t c = 0; c < nc; c++) {
            if (!redraw[c]) continue;
            nshadow++;
            f->BindFramebuffer(BR__GL_FRAMEBUFFER, g->shadow_fbo[c]);
            int32_t const *dr = g->casc_draw[c];
            b32 part = dr[0] > 0 || dr[1] > 0 || dr[2] < g->shadow_n || dr[3] < g->shadow_n;
            if (part) {
                f->Enable(BR__GL_SCISSOR_TEST);
                f->Scissor(dr[0], dr[1], dr[2] - dr[0], dr[3] - dr[1]);
            }
            float one = 1;
            f->ClearNamedFramebufferfv(g->shadow_fbo[c], BR__GL_DEPTH, 0, &one);
            for (int32_t b = cb0[c]; b < cb1[c]; b++) {
                int32_t pp = L.batches[b].pipe & ~2;
                if (((pp >> 7) & 3) == 2) continue;   // (blended: not drawn into shadow maps)
                unsigned p = br__prog(e, BR__P_SHADOW, pp);
                if (p) f->ProgramUniformMatrix4fv(p, br__loc(e, p, "u_lvp"), 1, 0, vps[c].m);
                if (p && BR__ES) f->ProgramUniform1i(p, br__loc(e, p, "u_pancake"), G->noclamp);
            }
            br__draw_batches(e, &L, cb0[c], cb1[c], BR__P_SHADOW, 0, 1, 0, 0, &calls);
            if (part) f->Disable(BR__GL_SCISSOR_TEST);
        }
        if (!G->noclamp) f->Disable(BR__GL_DEPTH_CLAMP);
        f->Disable(BR__GL_POLYGON_OFFSET_FILL);
        f->ColorMask(1, 1, 1, 1);
    }
    for (int32_t t = 0; t < nspots; t++) {
        if (!sredraw[t]) continue;
        f->Enable(BR__GL_DEPTH_TEST);
        f->DepthFunc(BR__GL_LESS);
        f->DepthMask(1);
        f->Enable(BR__GL_POLYGON_OFFSET_FILL);
        f->PolygonOffset(1.5f, 1.0f);
        f->Disable(BR__GL_CULL_FACE);
        f->ColorMask(0, 0, 0, 0);
        f->BindFramebuffer(BR__GL_FRAMEBUFFER, g->spot_fbo);
        int32_t x = (t % 4) * BR__SPOT_TILE, y = (t / 4) * BR__SPOT_TILE;
        f->Viewport(x, y, BR__SPOT_TILE, BR__SPOT_TILE);
        f->Enable(BR__GL_SCISSOR_TEST);
        f->Scissor(x, y, BR__SPOT_TILE, BR__SPOT_TILE);
        float one = 1;
        f->ClearNamedFramebufferfv(g->spot_fbo, BR__GL_DEPTH, 0, &one);
        for (int32_t b = sb0[t]; b < sb1[t]; b++) {
            if (((L.batches[b].pipe >> 7) & 3) == 2) continue;   // (blended: not drawn into shadow maps)
            unsigned p = br__prog(e, BR__P_SHADOW, L.batches[b].pipe & ~2);
            if (p) f->ProgramUniformMatrix4fv(p, br__loc(e, p, "u_lvp"), 1, 0, spots[t].lvp.m);
            if (p && BR__ES) f->ProgramUniform1i(p, br__loc(e, p, "u_pancake"), 0);
        }
        br__draw_batches(e, &L, sb0[t], sb1[t], BR__P_SHADOW, 0, 1, 0, 0, &calls);
        f->Disable(BR__GL_SCISSOR_TEST);
        f->Disable(BR__GL_POLYGON_OFFSET_FILL);
        f->ColorMask(1, 1, 1, 1);
        nshadow++;
    }
    f->BindTextureUnit(0, nc ? g->shadow_tex : G->dummy_shadow);
    br__mark(e, g, 1);
    f->Viewport(0, 0, g->rw, g->rh);
    f->Enable(BR__GL_DEPTH_TEST);
    f->DepthFunc(BR__GL_GREATER);
    float zero4[4] = {0, 0, 0, 0}, zero = 0;
    unsigned mfbo = g->msaa > 1 ? g->ms_fbo : g->post ? g->hdr_fbo : g->out_fbo;
    unsigned mdepth = g->msaa > 1 ? (BR__ES ? 0 : g->ms_depth) : g->post ? g->ms_depth : g->out_depth;   // (GLES3: a renderbuffer)
    b32 pre = (feat & BR_PREPASS) != 0;
    if (!pre && (feat & BR_AO)) {
        // occlusion alone: a single-sampled depth pass of its own (cheaper
        // than a multisampled prepass when geometry, not shading, costs)
        f->BindFramebuffer(BR__GL_FRAMEBUFFER, g->pre_fbo);
        f->ClearNamedFramebufferfv(g->pre_fbo, BR__GL_DEPTH, 0, &zero);
        f->ColorMask(0, 0, 0, 0);
        br__draw_batches(e, &L, mb0, mb1, BR__P_DEPTH, 0, 1, 0, 0, &calls);
        f->ColorMask(1, 1, 1, 1);
    }
    if (pre) {
        // depth first, into the main pass's own depth: the main pass then
        // shades each pixel once (depth equal), however deep the overdraw
        f->BindFramebuffer(BR__GL_FRAMEBUFFER, mfbo);
        f->ClearNamedFramebufferfv(mfbo, BR__GL_DEPTH, 0, &zero);
        f->ColorMask(0, 0, 0, 0);
        br__draw_batches(e, &L, mb0, mb1, BR__P_DEPTH, 0, 1, 0, 0, &calls);
        f->ColorMask(1, 1, 1, 1);
        if (g->pre_fbo) {   // a single-sampled copy for occlusion
            f->BlitNamedFramebuffer(mfbo, g->pre_fbo, 0, 0, g->rw, g->rh, 0, 0, g->rw, g->rh, BR__GL_DEPTH_BUFFER_BIT, BR__GL_NEAREST);
            calls++;
        }
    }
    br__mark(e, g, 2);
    if (feat & BR_AO) {
        unsigned pa = br__prog(e, BR__P_AO, 0), pb = br__prog(e, BR__P_AOBLUR, 0);
        int32_t aw = BR__MAX(1, g->rw / 2), ah = BR__MAX(1, g->rh / 2);
        f->Disable(BR__GL_DEPTH_TEST);
        f->Disable(BR__GL_CULL_FACE);
        f->Viewport(0, 0, aw, ah);
        if (pa && pb) {
            br_camera cc = br__cam_fill(v->cam);
            float radius = v->d.ao_radius > 0 ? v->d.ao_radius : 0.6f;
            if (cc.ortho > 0) radius = BR__MAX(radius, cc.ortho * 0.02f);
            f->ProgramUniform1f(pa, br__loc(e, pa, "u_radius"), radius);
            f->ProgramUniform2f(pa, br__loc(e, pa, "u_src_px"), 1.0f / (float)g->rw, 1.0f / (float)g->rh);
            f->ProgramUniform1i(pa, br__loc(e, pa, "u_samples"), 8);
            f->BindFramebuffer(BR__GL_FRAMEBUFFER, g->ao_fbo[0]);
            f->BindTextureUnit(4, g->pre_depth);
            br__fullscreen(e, pa);
            f->BindFramebuffer(BR__GL_FRAMEBUFFER, g->ao_fbo[1]);
            f->BindTextureUnit(4, g->ao_tex[0]);
            br__fullscreen(e, pb);
            calls += 2;
            f->BindTextureUnit(3, g->ao_tex[1]);
        }
        f->Viewport(0, 0, g->rw, g->rh);
        f->Enable(BR__GL_DEPTH_TEST);
    }
    br__mark(e, g, 3);
    // the main pass
    f->BindTextureUnit(4, nspots && g->spot_tex ? g->spot_tex : G->dummy_spot);
    f->BindFramebuffer(BR__GL_FRAMEBUFFER, mfbo);
    if (!g->post) f->Enable(BR__GL_FRAMEBUFFER_SRGB);
    br_v4 bg = v->d.background;
    if (bg.x == 0 && bg.y == 0 && bg.z == 0 && bg.w == 0) bg = br__v4(0.035f, 0.04f, 0.05f, 1);
    // the background is a display color: alpha 0, not tone mapped
    float bgc[4] = {bg.x, bg.y, bg.z, g->post ? 0.0f : bg.w};
    f->ClearNamedFramebufferfv(mfbo, BR__GL_COLOR, 0, bgc);
    if (pre) {
        f->DepthFunc(BR__GL_EQUAL);
        f->DepthMask(0);
        br__draw_batches(e, &L, mb0, mb1, BR__P_MESH, 0, 1, 0, &tris, &calls);
        f->DepthFunc(BR__GL_GREATER);
        f->DepthMask(1);
        br__draw_batches(e, &L, mb0, mb1, BR__P_MESH, 0, 1, 2, &tris, &calls);
    } else {
        f->ClearNamedFramebufferfv(mfbo, BR__GL_DEPTH, 0, &zero);
        f->DepthFunc(BR__GL_GREATER);
        f->DepthMask(1);
        br__draw_batches(e, &L, mb0, mb1, BR__P_MESH, 0, 1, 1, &tris, &calls);
    }
    f->Disable(BR__GL_CULL_FACE);
    if (feat & BR_SKY) {
        unsigned ps = br__prog(e, BR__P_SKY, 0);
        if (ps) {
            b32 img = e->env.kind == BR_ENV_IMAGE && G->envimg;
            f->ProgramUniform1i(ps, br__loc(e, ps, "u_image"), img);
            f->ProgramUniform1f(ps, br__loc(e, ps, "u_rot"), e->env.rotation);
            f->ProgramUniform1f(ps, br__loc(e, ps, "u_intensity"), e->env.intensity > 0 ? e->env.intensity : 1);
            f->BindTextureUnit(6, img ? G->envimg : G->dummy_ao);
            f->DepthFunc(BR__GL_GEQUAL);
            f->DepthMask(0);
            br__fullscreen(e, ps);
            calls++;
        }
    }
    if (feat & BR_GRID) {
        unsigned pgr = br__prog(e, BR__P_GRID, 0);
        if (pgr) {
            f->Enable(BR__GL_BLEND);
            f->BlendFunc(BR__GL_ONE, BR__GL_ONE_MINUS_SRC_ALPHA);
            f->DepthFunc(BR__GL_GREATER);
            f->DepthMask(0);
            f->ColorMask(1, 1, 1, 0);   // the tone map weight of what is under it stays
            f->UseProgram(pgr);
            f->DrawArrays(BR__GL_TRIANGLES, 0, 6);
            f->ColorMask(1, 1, 1, 1);
            calls++;
            f->Disable(BR__GL_BLEND);
        }
    }
    f->DepthMask(1);
    f->DepthFunc(BR__GL_GREATER);
    br__hook(e, v, BR_HOOK_OPAQUE, mfbo, g->rw, g->rh, g->msaa, mdepth, &cm);
    br__mark(e, g, 4);
    f->BindFramebuffer(BR__GL_FRAMEBUFFER, mfbo);
    f->BindVertexArray(G->vao);
    if (!BR__ES) f->BindBuffer(BR__GL_DRAW_INDIRECT_BUFFER, G->stream_cmds);
    f->Enable(BR__GL_DEPTH_TEST);
    f->Enable(BR__GL_BLEND);
    f->BlendFunc(BR__GL_ONE, BR__GL_ONE_MINUS_SRC_ALPHA);
    f->DepthMask(0);
    br__draw_batches(e, &L, mb0, mb1, BR__P_MESH, 2, 2, 1, &tris, &calls);
    f->DepthMask(1);
    f->Disable(BR__GL_BLEND);
    br__hook(e, v, BR_HOOK_BLEND, mfbo, g->rw, g->rh, g->msaa, mdepth, &cm);
    br__mark(e, g, 5);
    f->Disable(BR__GL_DEPTH_TEST);
    f->Disable(BR__GL_CULL_FACE);
    if (g->post) {
        f->Disable(BR__GL_FRAMEBUFFER_SRGB);
        // multisampled: the post pass resolves after tone mapping itself,
        // and bloom reads the samples it needs (GLES3: resolved here, into
        // the HDR picture, before tone mapping)
        if (BR__ES && g->msaa > 1) {
            f->BlitNamedFramebuffer(g->ms_fbo, g->hdr_fbo, 0, 0, g->rw, g->rh, 0, 0, g->rw, g->rh, BR__GL_COLOR_BUFFER_BIT, BR__GL_NEAREST);
            calls++;
        }
        if (feat & BR_OUTLINE) {
            f->BindFramebuffer(BR__GL_FRAMEBUFFER, g->mask_fbo);
            f->ClearNamedFramebufferfv(g->mask_fbo, BR__GL_COLOR, 0, zero4);
            f->BindVertexArray(G->vao);
            br__draw_batches(e, &L, ob0, ob1, BR__P_OUTLINE, 0, 2, 0, 0, &calls);
        }
        if (feat & BR_BLOOM && g->nbloom > 0) {
            unsigned pd = br__prog(e, BR__P_BLOOMDOWN, 0), pu = br__prog(e, BR__P_BLOOMUP, 0);
            if (pd && pu) {
                int lf = br__loc(e, pd, "u_first"), lpx = br__loc(e, pd, "u_src_px"), upx = br__loc(e, pu, "u_src_px");
                int32_t sw = g->rw, sh = g->rh;
                f->ProgramUniform1i(pd, br__loc(e, pd, "u_ms"), !BR__ES && g->msaa > 1);
                if (!BR__ES) f->BindTextureUnit(7, g->msaa > 1 ? g->ms_color : G->dummy_ms);
                for (int32_t i = 0; i < g->nbloom; i++) {
                    int32_t dw = i ? sw / 2 : sw / 4, dh = i ? sh / 2 : sh / 4;
                    f->BindFramebuffer(BR__GL_FRAMEBUFFER, g->bloom_fbo[i]);
                    f->Viewport(0, 0, dw, dh);
                    f->BindTextureUnit(4, i ? g->bloom_tex[i - 1] : g->hdr_tex);
                    f->ProgramUniform1i(pd, lf, i == 0);
                    f->ProgramUniform2f(pd, lpx, 1.0f / (float)sw, 1.0f / (float)sh);
                    br__fullscreen(e, pd);
                    calls++;
                    sw = dw;
                    sh = dh;
                }
                f->Enable(BR__GL_BLEND);
                f->BlendFunc(BR__GL_ONE, BR__GL_ONE);
                for (int32_t i = g->nbloom - 1; i > 0; i--) {
                    int32_t dw = (g->rw / 4) >> (i - 1), dh = (g->rh / 4) >> (i - 1);
                    f->BindFramebuffer(BR__GL_FRAMEBUFFER, g->bloom_fbo[i - 1]);
                    f->Viewport(0, 0, dw, dh);
                    f->BindTextureUnit(4, g->bloom_tex[i]);
                    f->ProgramUniform2f(pu, upx, 1.0f / (float)((g->rw / 4) >> i), 1.0f / (float)((g->rh / 4) >> i));
                    br__fullscreen(e, pu);
                    calls++;
                }
                f->Disable(BR__GL_BLEND);
            }
        }
        unsigned pp = br__prog(e, BR__P_POST, 0), pc = br__prog(e, BR__P_COPY, 0);
        b32 direct = !(feat & BR_REFINE);   // nothing to accumulate: straight to the output
        if (pp && !BR__ES) {
            f->ProgramUniform1i(pp, br__loc(e, pp, "u_samples"), g->msaa);
            f->BindTextureUnit(7, g->msaa > 1 ? g->ms_color : G->dummy_ms);
        }
        if (pp && pc && direct) {
            f->Viewport(0, 0, g->w, g->h);
            f->BindFramebuffer(BR__GL_FRAMEBUFFER, g->out_fbo);
            f->Enable(BR__GL_FRAMEBUFFER_SRGB);
            f->ProgramUniform1i(pp, br__loc(e, pp, "u_direct"), 1);
            f->ProgramUniform1i(pp, br__loc(e, pp, "u_has_bloom"), (feat & BR_BLOOM) && g->nbloom > 0);
            f->ProgramUniform1i(pp, br__loc(e, pp, "u_has_outline"), (feat & BR_OUTLINE) != 0);
            f->BindTextureUnit(4, g->hdr_tex);
            f->BindTextureUnit(5, g->nbloom ? g->bloom_tex[0] : g->hdr_tex);
            f->BindTextureUnit(6, g->mask_tex ? g->mask_tex : G->dummy_ao);
            br__fullscreen(e, pp);
            calls++;
        } else if (pp && pc) {
            f->ProgramUniform1i(pp, br__loc(e, pp, "u_direct"), 0);
            f->Viewport(0, 0, g->rw, g->rh);
            f->BindFramebuffer(BR__GL_FRAMEBUFFER, g->acc_fbo);
            f->ProgramUniform1i(pp, br__loc(e, pp, "u_has_bloom"), (feat & BR_BLOOM) && g->nbloom > 0);
            f->ProgramUniform1i(pp, br__loc(e, pp, "u_has_outline"), (feat & BR_OUTLINE) != 0);
            f->BindTextureUnit(4, g->hdr_tex);
            f->BindTextureUnit(5, g->nbloom ? g->bloom_tex[0] : g->hdr_tex);
            f->BindTextureUnit(6, g->mask_tex ? g->mask_tex : G->dummy_ao);
            // refinement: a running average, frame k weighted 1/(k+1); the
            // first frame replaces what was there rather than blending with
            // it (0 times a NaN left in a new texture is still NaN)
            float a = 1.0f / (float)(v->refine + 1);
            if (v->refine > 0) f->Enable(BR__GL_BLEND);
            f->BlendColor(0, 0, 0, a);
            f->BlendFunc(BR__GL_CONSTANT_ALPHA, BR__GL_ONE_MINUS_CONSTANT_ALPHA);
            br__fullscreen(e, pp);
            f->Disable(BR__GL_BLEND);
            f->Viewport(0, 0, g->w, g->h);
            f->BindFramebuffer(BR__GL_FRAMEBUFFER, g->out_fbo);
            f->Enable(BR__GL_FRAMEBUFFER_SRGB);
            f->ProgramUniform1i(pc, br__loc(e, pc, "u_encode"), 0);
            f->BindTextureUnit(4, g->acc_tex);
            br__fullscreen(e, pc);
            calls += 2;
        }
    } else if (g->msaa > 1) {
        f->Enable(BR__GL_FRAMEBUFFER_SRGB);
        f->BlitNamedFramebuffer(g->ms_fbo, g->out_fbo, 0, 0, g->rw, g->rh, 0, 0, g->w, g->h, BR__GL_COLOR_BUFFER_BIT, BR__GL_NEAREST);
    }
    f->Viewport(0, 0, g->w, g->h);
    f->Enable(BR__GL_FRAMEBUFFER_SRGB);
    br__hook(e, v, BR_HOOK_OVERLAY, g->out_fbo, g->w, g->h, 1, 0, &cm);
    if (v->d.to_framebuffer) {
        unsigned pc = br__prog(e, BR__P_COPY, 0);
        if (pc) {
            f->Disable(BR__GL_FRAMEBUFFER_SRGB);
            f->BindFramebuffer(BR__GL_FRAMEBUFFER, v->d.framebuffer);
            f->ProgramUniform1i(pc, br__loc(e, pc, "u_encode"), 1);
            f->BindTextureUnit(4, g->out_tex);
            br__fullscreen(e, pc);
            calls++;
        }
    }
    br__mark(e, g, 6);
    g->qused[g->frame & 3] = 1;
    g->frame++;
    // leave GL as a host expects
    f->Disable(BR__GL_FRAMEBUFFER_SRGB);
    f->Disable(BR__GL_DEPTH_TEST);
    f->Disable(BR__GL_CULL_FACE);
    f->Disable(BR__GL_BLEND);
    f->DepthMask(1);
    br__clipctl(e, 0);
    f->BindFramebuffer(BR__GL_FRAMEBUFFER, 0);
    f->BindVertexArray(0);
    f->UseProgram(0);
    br__glcheck(e, "br_draw");
    br_reset(sa, mk);
    v->ever = 1;
    v->drawn_version = e->version;
    v->drawn_cam = v->cam;
    v->st.drawn = nvis;
    v->st.culled = e->ndrawable - nvis;
    v->st.commands = L.ncmds;
    v->st.calls = calls;
    v->st.triangles = tris;
    v->st.shadow_maps_drawn = nshadow;
    v->st.refine_index = v->refine;
    v->st.gpu_bytes = G->bytes + g->bytes;
    v->st.frames_drawn++;
    v->st.cpu_draw_ms = br__ms(e) - t0;
    v->st.cpu_cull_ms = tc1 - tc0;
    v->st.cpu_shadow_ms = tc2 - tc1;
    v->st.cpu_submit_ms = br__ms(e) - tcpu;
    return 1;
}

static int32_t br__gl_read(br_engine *e, br__view *v, uint8_t *rgba)
{
    br__vgl *g = v->g;
    if (!g || !g->built || !v->ever) return 0;
    br__glf *f = &e->gl->f;
    iz row = (iz)g->w * 4, n = row * g->h;
    f->PixelStorei(BR__GL_PACK_ALIGNMENT, 1);
    if (BR__ES) {
        f->BindFramebuffer(BR__GL_READ_FRAMEBUFFER, g->out_fbo);
        f->ReadPixels(0, 0, g->w, g->h, BR__GL_RGBA, BR__GL_UNSIGNED_BYTE, rgba);
        f->BindFramebuffer(BR__GL_READ_FRAMEBUFFER, 0);
    } else {
        f->GetTextureImage(g->out_tex, 0, BR__GL_RGBA, BR__GL_UNSIGNED_BYTE, (int)n, rgba);
    }
    // rows bottom first to top first
    for (int32_t y = 0; y < g->h / 2; y++) {
        uint8_t *a = rgba + y * row, *b = rgba + (g->h - 1 - y) * row;
        for (iz k = 0; k < row; k++) { uint8_t t = a[k]; a[k] = b[k]; b[k] = t; }
    }
    br__glcheck(e, "br_view_read");
    return 1;
}

// Asynchronous readback: the picture copied into a pixel-pack buffer behind
// a fence; read out once the fence has passed, never waiting for it.
static void br__gl_read_copy(br_engine *e, br__vgl *g, int s)
{
    br__glf *f = &e->gl->f;
    iz n = (iz)g->w * g->h * 4;
    if (!g->rb_buf[s]) {
        f->CreateBuffers(1, &g->rb_buf[s]);
        f->NamedBufferStorage(g->rb_buf[s], (ptrdiff_t)n, 0, BR__GL_MAP_READ_BIT | BR__GL_CLIENT_STORAGE_BIT);
        g->bytes += n;
    }
    f->BindFramebuffer(BR__GL_READ_FRAMEBUFFER, g->out_fbo);
    f->BindBuffer(BR__GL_PIXEL_PACK_BUFFER, g->rb_buf[s]);
    f->PixelStorei(BR__GL_PACK_ALIGNMENT, 1);
    f->ReadPixels(0, 0, g->w, g->h, BR__GL_RGBA, BR__GL_UNSIGNED_BYTE, 0);
    f->BindBuffer(BR__GL_PIXEL_PACK_BUFFER, 0);
    f->BindFramebuffer(BR__GL_READ_FRAMEBUFFER, 0);
    g->rb_sync[s] = f->FenceSync(BR__GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    f->Flush();   // the fence reaches the GPU even if nothing else is sent
    g->rb_w[s] = g->w;
    g->rb_h[s] = g->h;
    g->rb_seq[s] = ++g->rb_next;
    g->rb_want = 0;
    br__glcheck(e, "br_view_read_begin");
}

// Both copies in flight and neither finished: the GPU is two pictures
// behind, and a picture drawn now could only be dropped or queued behind
// them. (Copies finished but never read out hold nothing up.)
static b32 br__gl_read_busy(br_engine *e, br__view *v)
{
    br__vgl *g = v->g;
    if (BR__ES || !g || !g->rb_sync[0] || !g->rb_sync[1]) return 0;
    br__glf *f = &e->gl->f;
    for (int s = 0; s < 2; s++) {
        unsigned r = f->ClientWaitSync(g->rb_sync[s], 0, 0);
        if (r == BR__GL_ALREADY_SIGNALED || r == BR__GL_CONDITION_SATISFIED) return 0;
    }
    return 1;
}

static int32_t br__gl_read_begin(br_engine *e, br__view *v)
{
    br__vgl *g = v->g;
    if (!g || !g->built || !v->ever) return 0;
    if (BR__ES) { g->rb_want = 1; return 1; }   // (GLES3: read at the end, waiting)
    if (g->rb_sync[0] && g->rb_sync[1]) { g->rb_want = 1; return 1; }   // run by the next end that frees one
    br__gl_read_copy(e, g, g->rb_sync[0] ? 1 : 0);
    return 1;
}

static int32_t br__gl_read_end(br_engine *e, br__view *v, uint8_t *rgba)
{
    br__vgl *g = v->g;
    if (!g || !g->built) return 0;
    if (BR__ES) {
        // GLES3: a plain read, waiting for the GPU (WebGL's fences are seen
        // only between tasks; in a browser the canvas is the display, and
        // reading back is for tests and screenshots)
        b32 want = g->rb_want && g->w == BR__CLAMP(v->d.width, 1, 16384) && g->h == BR__CLAMP(v->d.height, 1, 16384);
        g->rb_want = 0;
        return want ? br__gl_read(e, v, rgba) : 0;
    }
    br__glf *f = &e->gl->f;
    int32_t w = BR__CLAMP(v->d.width, 1, 16384), h = BR__CLAMP(v->d.height, 1, 16384);
    int best = -1;
    for (int s = 0; s < 2; s++) {
        if (!g->rb_sync[s]) continue;
        if (g->rb_w[s] != w || g->rb_h[s] != h) {   // begun at another size
            f->DeleteSync(g->rb_sync[s]);
            g->rb_sync[s] = 0;
            continue;
        }
        unsigned r = f->ClientWaitSync(g->rb_sync[s], 0, 0);   // no flush, no wait: a query
        if ((r == BR__GL_ALREADY_SIGNALED || r == BR__GL_CONDITION_SATISFIED) && (best < 0 || g->rb_seq[s] > g->rb_seq[best]))
            best = s;
    }
    if (best < 0) return 0;
    // the newest finished copy; any older one is stale now
    for (int s = 0; s < 2; s++)
        if (g->rb_sync[s] && g->rb_seq[s] <= g->rb_seq[best] && s != best) { f->DeleteSync(g->rb_sync[s]); g->rb_sync[s] = 0; }
    iz row = (iz)w * 4;
    uint8_t const *p = (uint8_t const *)f->MapNamedBufferRange(g->rb_buf[best], 0, (ptrdiff_t)(row * h), BR__GL_MAP_READ_BIT);
    if (p)   // rows bottom first to top first, copied once
        for (int32_t y = 0; y < h; y++) memcpy(rgba + (iz)y * row, p + (iz)(h - 1 - y) * row, (size_t)row);
    f->UnmapNamedBuffer(g->rb_buf[best]);
    f->DeleteSync(g->rb_sync[best]);
    g->rb_sync[best] = 0;
    if (g->rb_want && g->w == w && g->h == h) br__gl_read_copy(e, g, best);   // the copy asked for meanwhile
    br__glcheck(e, "br_view_read_end");
    return p != 0;
}

int32_t br_draw(br_engine *e, br_view vh)
{
    br__view *v = br__viewp(e, vh);
    if (!v || e->lost) return 0;
    if (!e->gl) {
        // no GPU: the view still follows its camera and the version
        br__cam_step(e, v);
        b32 changed = !v->ever || v->drawn_version != e->version || memcmp(&v->drawn_cam, &v->cam, sizeof v->cam);
        v->ever = 1;
        v->drawn_version = e->version;
        v->drawn_cam = v->cam;
        v->refine = v->d.refine_frames > 0 ? v->d.refine_frames : 16;
        return changed;
    }
    // whose context is current is checked only when there is something to
    // draw: a frame where nothing changed stays free
    int32_t rf = v->d.refine_frames > 0 ? v->d.refine_frames : 16;
    b32 idle = v->g && v->g->built && v->ever && v->drawn_version == e->version && !v->glide && !v->path &&
               !memcmp(&v->drawn_cam, &v->cam, sizeof v->cam) && !e->any_dirty && !e->topo_dirty && !e->drawable_dirty &&
               !e->mats_dirty && !e->env_dirty && !((v->g->feat & BR_REFINE) && v->refine < rf);
    if (!idle && !br__gl_here(e, "br_draw")) return 0;
    if (br__gl_read_busy(e, v)) return 0;   // the GPU is behind: the picture waits, its change kept
    // while br_view_warm says its programs are still compiling, a
    // preview: simple shading (base color, the sun unshadowed, the ambient
    // light; no material code), no effects, straight to the output, once
    // its own few programs are built; programs still compiling are left out
    // (see br__prog). The full picture follows when they are done.
    if (v->warming) {
        br__progent *pp = br__issue(e, BR__P_PREVIEW, 0);
        br__progent *pc = v->d.to_framebuffer ? br__issue(e, BR__P_COPY, 0) : 0;
        if (!pp || !br__compiled(e, pp) || (pc && !br__compiled(e, pc))) return 0;
        // drawn again only when the camera moves, not for motion: frames
        // queued behind the compiles in a browser's GPU process delay them
        // (a turning model: the full picture 3 s later)
        br__cam_step(e, v);
        if (v->previewed && !memcmp(&v->drawn_cam, &v->cam, sizeof v->cam) && v->g && v->g->w == v->d.width &&
            v->g->h == v->d.height)
            return 0;
        v->preview_now = 1;
        e->gl->nowait = 1;
        int32_t r = br__gl_draw(e, v);
        e->gl->nowait = 0;
        v->preview_now = 0;
        if (r) v->previewed = 1;
        return r;
    }
    if (v->previewed && v->g) v->g->built = 0;   // (the full picture: its targets made)
    v->previewed = 0;
    return br__gl_draw(e, v);
}

// ---- Programs ahead of time ----------------------------------------------

int32_t br_view_warm(br_engine *e, br_view vh)
{
    br__view *v = br__viewp(e, vh);
    if (!v || !e->gl || e->lost || !br__gl_here(e, "br_view_warm")) return 0;
    br__gl *g = e->gl;
    uint32_t feat = br__feat(v), layers = v->d.layers ? v->d.layers : 0xffffffffu;
    // the pipelines the scene has (a bit each: pipelines are 9 bits), and
    // which of them cast shadows or have outlines
    uint32_t seen[512 / 32], cast[512 / 32], outl[512 / 32];
    memset(seen, 0, sizeof seen);
    memset(cast, 0, sizeof cast);
    memset(outl, 0, sizeof outl);
    // (read from the nodes, as br_update has not yet seen new ones)
    for (int32_t i = 1; i <= e->nodes.hi; i++) {
        if (!(e->nodes.gen[i] & 1) || !e->mesh[i] || e->hidden[i] || !(e->layers[i] & layers)) continue;
        int32_t m = e->mat[i];
        uint32_t pp = (uint32_t)br__pipe_of(e, i) & 511u;
        b32 caster = !(e->flags[i] & BR_NO_SHADOW) && !(pp & 2) && ((pp >> 7) & 3) != 2 &&
                     !(m && (e->mats.gen[m] & 1) && (e->matv[m].d.flags & BR_MAT_NO_SHADOW));
        seen[pp >> 5] |= 1u << (pp & 31);
        if (caster) cast[pp >> 5] |= 1u << (pp & 31);
        if (e->flags[i] & BR_OUTLINE_MASK) outl[pp >> 5] |= 1u << (pp & 31);
    }
    b32 shadows = 0;
    for (int32_t s = 1; s <= e->lights.hi && (feat & BR_SHADOWS); s++)
        if ((e->lights.gen[s] & 1) && e->lightv[s].d.shadows) shadows = 1;
    // every program br__gl_draw would ask for, as br__draw_batches keys them
    int32_t want[600][2], n = 0;
#define BR__WANT(k, p) do { if (n < 600) { want[n][0] = (k); want[n][1] = (p); n++; } } while (0)
    for (int32_t pp = 0; pp < 512; pp++) {
        if (!(seen[pp >> 5] >> (pp & 31) & 1)) continue;
        int32_t alpha = (pp >> 7) & 3;
        if (pp & 2) { BR__WANT(BR__P_LINE, 0); continue; }
        BR__WANT(BR__P_MESH, pp);
        if ((feat & (BR_PREPASS | BR_AO)) && alpha <= 1) BR__WANT(BR__P_DEPTH, pp);
        if (shadows && alpha <= 1 && (cast[pp >> 5] >> (pp & 31) & 1)) BR__WANT(BR__P_SHADOW, pp);
        if ((feat & BR_OUTLINE) && (outl[pp >> 5] >> (pp & 31) & 1)) BR__WANT(BR__P_OUTLINE, pp & 1);
    }
    if (feat & BR_SKY) BR__WANT(BR__P_SKY, 0);
    if (feat & BR_GRID) BR__WANT(BR__P_GRID, 0);
    if (feat & BR_AO) { BR__WANT(BR__P_AO, 0); BR__WANT(BR__P_AOBLUR, 0); }
    if (feat & BR_BLOOM) { BR__WANT(BR__P_BLOOMDOWN, 0); BR__WANT(BR__P_BLOOMUP, 0); }
    if (feat & BR_HDR) BR__WANT(BR__P_POST, 0);
    if ((feat & BR_HDR) || v->d.to_framebuffer) BR__WANT(BR__P_COPY, 0);
    if (e->env_dirty) BR__WANT(BR__P_ENV, 0);
    if (!g->dfg_done) BR__WANT(BR__P_DFG, 0);
#undef BR__WANT
    // when any is new, a preview's programs first (see br_draw), the rest
    // a frame after they are built (time for the preview to be drawn): a
    // browser's GPU process may compile one at a time, in order, and answer
    // any question (whether one is done, a uniform's location) only after
    // everything begun before it
    b32 fresh = 0;
    for (int32_t i = 0; i < n && !fresh; i++) {
        uint64_t key = 0;
        fresh = !br__issue_find(e, want[i][0], want[i][1], &key);
    }
    if (fresh) {
        br__progent *pp = br__issue(e, BR__P_PREVIEW, 0);
        br__progent *pc = v->d.to_framebuffer ? br__issue(e, BR__P_COPY, 0) : 0;
        if ((pp && !br__compiled(e, pp)) || (pc && !br__compiled(e, pc)) || !v->preview_ready) {
            v->preview_ready = (!pp || br__compiled(e, pp)) && (!pc || br__compiled(e, pc));
            v->warming = 1;
            return 0;
        }
    }
    for (int32_t i = 0; i < n; i++) br__issue(e, want[i][0], want[i][1]);
    // done when none is still compiling (asked without waiting)
    // done when none is still compiling (asked without waiting; whether
    // the driver can say is asked once, not each time: an error query is
    // a round trip in a browser, which waits there for every compile begun,
    // and brayer-webgl.js always answers; a driver that cannot: all taken
    // as done, and the first draw waits)
    int32_t busy = 0;
    for (int32_t i = 0; i < g->nprogs; i++)
        if (g->progs[i].pend && !br__compiled(e, &g->progs[i])) busy++;
    v->warming = busy > 0;
    if (busy) return 0;
    br__finish_all(e);
    return 1;
}

// ---- A lost context ----------------------------------------------------

void br_gpu_lost(br_engine *e)
{
    if (!e || e->lost || !e->gl) return;
    e->gl_lost = e->gl;   // its names are dead: forgotten, never deleted
    e->gl = 0;
    e->lost = 1;
    for (int32_t s = 1; s <= e->views.hi; s++)
        if ((e->views.gen[s] & 1) && e->viewv[s] && e->viewv[s]->g) memset(e->viewv[s]->g, 0, sizeof *e->viewv[s]->g);
}

int32_t br_gpu_restore(br_engine *e)
{
    if (!e || !e->lost) return e && e->gl;
    if (!e->restorable) {
        br__diag(e, BR_D_GL, "br_gpu_restore: the engine kept no copies (br_desc.restorable): make the scene again");
        return 0;
    }
    if (!br__gl_init(e)) {
        br__diag(e, BR_D_GL, "br_gpu_restore: the new context cannot draw");
        e->gl = 0;
        return 0;
    }
    e->lost = 0;
    // geometry, textures and instances again; materials and the
    // environment when next drawn (the environment's picture now)
    int32_t missing = 0;
    for (int32_t s = 1; s <= e->meshes.hi; s++) {
        if (!(e->meshes.gen[s] & 1)) continue;
        br__mesh *m = &e->meshv[s];
        if (m->keep_v) br__gl_mesh(e, m->keep_v, m->vfirst, m->vcount, m->keep_i, m->ifirst, m->icount, m->lines);
        else missing++;
    }
    for (int32_t s = 1; s <= e->texs.hi; s++) {
        if (!(e->texs.gen[s] & 1)) continue;
        br__tex *t = &e->texv[s];
        if (!t->keep || !br__gl_tex(e, t->cls, t->layer, t->srgb, t->keep)) missing++;
    }
    if (missing) br__diag(e, BR_D_OOM, "br_gpu_restore: some meshes or textures had no copy kept (the arena was full)");
    e->ginst_lo = 1;
    e->ginst_hi = e->nodes.hi;
    e->mats_dirty = 1;
    if (e->keep_env && e->env.kind == BR_ENV_IMAGE) e->env.pixels = e->keep_env;
    br__env_upload(e);
    br__gl_bake_now(e);
    e->env.pixels = 0;
    e->version++;
    return 1;
}

// ======================================================================
// glTF 2.0
// ======================================================================

// JSON, parsed into a flat array of values: objects and arrays know their
// first child and every value its next sibling. Depth is capped (no
// recursion on the input's nesting); strings stay as slices of the input
// with escapes left in (glTF names and URIs need only ASCII; URIs with
// escapes are refused).
enum { BR__J_NULL, BR__J_BOOL, BR__J_NUM, BR__J_STR, BR__J_ARR, BR__J_OBJ };
typedef struct { int32_t type, first, next, count; br_str s; double num; } br__jv;
typedef struct { br__jv *v; int32_t n, cap; b32 bad; } br__json;

#define BR__JSON_DEPTH 64

static b32 br__jspace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

static double br__jnum(char const *p, iz n, iz *used)
{
    iz i = 0;
    double sign = 1, v = 0;
    if (i < n && p[i] == '-') { sign = -1; i++; }
    if (i >= n || p[i] < '0' || p[i] > '9') { *used = 0; return 0; }
    while (i < n && p[i] >= '0' && p[i] <= '9') v = v * 10 + (p[i++] - '0');
    if (i < n && p[i] == '.') {
        i++;
        double f = 0.1;
        while (i < n && p[i] >= '0' && p[i] <= '9') { v += (p[i++] - '0') * f; f *= 0.1; }
    }
    if (i < n && (p[i] == 'e' || p[i] == 'E')) {
        i++;
        int es = 1, ex = 0;
        if (i < n && (p[i] == '+' || p[i] == '-')) es = p[i++] == '-' ? -1 : 1;
        while (i < n && p[i] >= '0' && p[i] <= '9') { if (ex < 400) ex = ex * 10 + (p[i] - '0'); i++; }
        double m = 1;
        for (int k = 0; k < ex && k < 400; k++) m *= 10;
        v = es > 0 ? v * m : v / m;
    }
    *used = i;
    return sign * v;
}

static int32_t br__jnew(br__json *j, int32_t type)
{
    if (j->n >= j->cap) { j->bad = 1; return -1; }
    br__jv *v = &j->v[j->n];
    memset(v, 0, sizeof *v);
    v->type = type;
    v->first = v->next = -1;
    return j->n++;
}

// Parses text into j (values from the arena). Returns the root or -1.
static int32_t br__json_parse(br_arena *a, br_str t, br__json *j)
{
    j->cap = (int32_t)BR__MIN(t.len / 2 + 16, 1 << 24);
    j->v = BR__NEW(a, br__jv, j->cap);
    j->n = 0;
    j->bad = 0;
    if (!j->v) return -1;
    int32_t stack[BR__JSON_DEPTH], last[BR__JSON_DEPTH];
    int32_t depth = 0, root = -1;
    b32 want_key = 0, after_key = 0;
    int32_t key = -1;
    char const *p = t.data;
    iz n = t.len, i = 0;
    for (;;) {
        while (i < n && br__jspace(p[i])) i++;
        if (i >= n) break;
        char c = p[i];
        int32_t parent = depth ? stack[depth - 1] : -1;
        b32 inobj = parent >= 0 && j->v[parent].type == BR__J_OBJ;
        if (c == '}' || c == ']') {
            if (!depth || (c == '}') != inobj || after_key) return -1;
            depth--;
            i++;
            want_key = 0;
            if (!depth) { while (i < n && br__jspace(p[i])) i++; return i == n ? root : -1; }
            continue;
        }
        if (c == ',') {
            if (!depth || last[depth - 1] < 0 || after_key) return -1;
            i++;
            want_key = inobj;
            continue;
        }
        if (c == ':') {
            if (!after_key) return -1;
            i++;
            after_key = 0;
            continue;
        }
        // a value (or, in an object, a key)
        int32_t v = -1;
        if (inobj && !after_key && key < 0) {
            if (c != '"') return -1;
        }
        if (c == '"') {
            iz k = i + 1;
            while (k < n && p[k] != '"') { if (p[k] == '\\') k++; k++; }
            if (k >= n) return -1;
            br_str s = {p + i + 1, k - i - 1};
            i = k + 1;
            if (inobj && key < 0) {
                v = br__jnew(j, BR__J_STR);
                if (v < 0) return -1;
                j->v[v].s = s;
                key = v;
                after_key = 1;
                continue;
            }
            v = br__jnew(j, BR__J_STR);
            if (v < 0) return -1;
            j->v[v].s = s;
        } else if (c == '{' || c == '[') {
            if (depth >= BR__JSON_DEPTH) return -1;
            v = br__jnew(j, c == '{' ? BR__J_OBJ : BR__J_ARR);
            if (v < 0) return -1;
            i++;
        } else if (c == 't' && n - i >= 4 && !memcmp(p + i, "true", 4)) {
            v = br__jnew(j, BR__J_BOOL); if (v < 0) return -1; j->v[v].num = 1; i += 4;
        } else if (c == 'f' && n - i >= 5 && !memcmp(p + i, "false", 5)) {
            v = br__jnew(j, BR__J_BOOL); if (v < 0) return -1; i += 5;
        } else if (c == 'n' && n - i >= 4 && !memcmp(p + i, "null", 4)) {
            v = br__jnew(j, BR__J_NULL); if (v < 0) return -1; i += 4;
        } else {
            iz used;
            double d = br__jnum(p + i, n - i, &used);
            if (!used) return -1;
            v = br__jnew(j, BR__J_NUM);
            if (v < 0) return -1;
            j->v[v].num = d;
            i += used;
        }
        if (want_key && !inobj) return -1;
        // link into the parent (objects: key then value, as siblings)
        if (parent < 0) {
            if (root >= 0) return -1;
            root = v;
        } else {
            int32_t first = inobj ? key : v;
            if (inobj) j->v[key].next = v;
            if (last[depth - 1] < 0) j->v[parent].first = first;
            else j->v[last[depth - 1]].next = first;
            last[depth - 1] = v;
            j->v[parent].count++;
            key = -1;
        }
        want_key = 0;
        if (j->v[v].type == BR__J_OBJ || j->v[v].type == BR__J_ARR) {
            stack[depth] = v;
            last[depth] = -1;
            depth++;
        } else if (!depth) {
            while (i < n && br__jspace(p[i])) i++;
            return i == n ? root : -1;
        }
    }
    return -1;
}

static int32_t br__jget(br__json const *j, int32_t obj, char const *k)
{
    if (obj < 0 || j->v[obj].type != BR__J_OBJ) return -1;
    for (int32_t c = j->v[obj].first; c >= 0; c = j->v[j->v[c].next].next)
        if (br__streq(j->v[c].s, k)) return j->v[c].next;
    return -1;
}

static int32_t br__jat(br__json const *j, int32_t arr, int32_t i)
{
    if (arr < 0 || j->v[arr].type != BR__J_ARR || i < 0 || i >= j->v[arr].count) return -1;
    int32_t c = j->v[arr].first;
    while (c >= 0 && i--) c = j->v[c].next;
    return c;
}

static double br__jnumv(br__json const *j, int32_t v, double def)
{
    return v >= 0 && (j->v[v].type == BR__J_NUM || j->v[v].type == BR__J_BOOL) ? j->v[v].num : def;
}

static double br__jf(br__json const *j, int32_t obj, char const *k, double def) { return br__jnumv(j, br__jget(j, obj, k), def); }

// An integer member, or def; -2 when present but not a small integer.
static int32_t br__ji(br__json const *j, int32_t obj, char const *k, int32_t def)
{
    int32_t v = br__jget(j, obj, k);
    if (v < 0) return def;
    double d = br__jnumv(j, v, -1e300);
    if (d != floor(d) || d < -1 || d > 1e9) return -2;
    return (int32_t)d;
}

static br_str br__js(br__json const *j, int32_t obj, char const *k)
{
    int32_t v = br__jget(j, obj, k);
    br_str z = {0, 0};
    return v >= 0 && j->v[v].type == BR__J_STR ? j->v[v].s : z;
}

static int32_t br__jcount(br__json const *j, int32_t arr)
{
    return arr >= 0 && j->v[arr].type == BR__J_ARR ? j->v[arr].count : 0;
}

static iz br__b64(char const *s, iz n, uint8_t *out)
{
    uint32_t acc = 0;
    int bits = 0;
    iz o = 0;
    for (iz i = 0; i < n; i++) {
        char c = s[i];
        int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52
              : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (c == '=') break;
        if (v < 0) return -1;
        acc = acc << 6 | (uint32_t)v;
        bits += 6;
        if (bits >= 8) { bits -= 8; out[o++] = (uint8_t)(acc >> bits); }
    }
    return o;
}

typedef struct {
    br_engine *e;
    br_arena *a;
    br__json j;
    int32_t root;
    br_gltfio const *io;
    br_str *bufs;
    int32_t nbufs;
    br_tex *tex[2];   // per glTF texture: linear, sRGB
    int32_t ntex;
    br_mat *mats;
    int32_t nmats;
    struct { br_mesh mesh; int32_t mat; } **prims;
    int32_t *nprims;
    int32_t nmeshes;
    br_node *nodes;
    int32_t nnodes;
    b32 bad;
} br__gl_tf;

static void br__tfbad(br__gl_tf *g, char const *why)
{
    if (!g->bad) br__diag(g->e, BR_D_GLTF, why);
    g->bad = 1;
}

static b32 br__tf_buffers(br__gl_tf *g, br_str bin)
{
    int32_t arr = br__jget(&g->j, g->root, "buffers");
    g->nbufs = br__jcount(&g->j, arr);
    if (g->nbufs > 4096) { br__tfbad(g, "glTF: too many buffers"); return 0; }
    g->bufs = BR__NEW(g->a, br_str, g->nbufs + 1);
    if (!g->bufs) return 0;
    for (int32_t i = 0; i < g->nbufs; i++) {
        int32_t b = br__jat(&g->j, arr, i);
        double len = br__jf(&g->j, b, "byteLength", -1);
        br_str uri = br__js(&g->j, b, "uri");
        br_str data = {0, 0};
        if (!uri.len) {
            if (i == 0) data = bin;
        } else if (uri.len > 5 && !memcmp(uri.data, "data:", 5)) {
            iz k = 0;
            while (k < uri.len && uri.data[k] != ',') k++;
            if (k < uri.len) {
                uint8_t *o = (uint8_t *)br_alloc(g->a, uri.len, 1);
                iz on = o ? br__b64(uri.data + k + 1, uri.len - k - 1, o) : -1;
                if (on >= 0) { data.data = (char const *)o; data.len = on; }
            }
        } else if (g->io && g->io->fetch) {
            if (!g->io->fetch(g->io->ctx, uri, g->a, &data)) { data.data = 0; data.len = 0; }
        }
        if (!data.data || len < 0 || len > (double)data.len) {
            br__tfbad(g, "glTF: a buffer is missing or shorter than its byteLength");
            return 0;
        }
        data.len = (iz)len;
        g->bufs[i] = data;
    }
    return 1;
}

// A view's bytes: its buffer slice, checked.
static b32 br__tf_view(br__gl_tf *g, int32_t vi, br_str *out, int32_t *stride)
{
    int32_t v = br__jat(&g->j, br__jget(&g->j, g->root, "bufferViews"), vi);
    if (v < 0) return 0;
    int32_t b = br__ji(&g->j, v, "buffer", -1);
    double off = br__jf(&g->j, v, "byteOffset", 0), len = br__jf(&g->j, v, "byteLength", -1);
    if (b < 0 || b >= g->nbufs || off < 0 || len < 0 || off + len > (double)g->bufs[b].len) return 0;
    out->data = g->bufs[b].data + (iz)off;
    out->len = (iz)len;
    *stride = br__ji(&g->j, v, "byteStride", 0);
    return *stride >= 0 && *stride <= 252;
}

// An accessor's elements as floats (normalized integers to [0,1] or
// [-1,1]), ncomp each; count returned, -1 on error.
static int32_t br__tf_acc(br__gl_tf *g, int32_t ai, int32_t want, float **out, uint32_t **outi)
{
    int32_t acc = br__jat(&g->j, br__jget(&g->j, g->root, "accessors"), ai);
    if (acc < 0) return -1;
    int32_t ct = br__ji(&g->j, acc, "componentType", -1), count = br__ji(&g->j, acc, "count", -1);
    br_str type = br__js(&g->j, acc, "type");
    int32_t nc = br__streq(type, "SCALAR") ? 1 : br__streq(type, "VEC2") ? 2 : br__streq(type, "VEC3") ? 3
               : br__streq(type, "VEC4") ? 4 : br__streq(type, "MAT4") ? 16 : 0;
    int32_t cs = ct == 5120 || ct == 5121 ? 1 : ct == 5122 || ct == 5123 ? 2 : ct == 5125 || ct == 5126 ? 4 : 0;
    if (!nc || !cs || count < 0 || count > (1 << 26) || (want && nc != want)) return -1;
    if (br__jget(&g->j, acc, "sparse") >= 0) return -1;
    b32 norm = br__jf(&g->j, acc, "normalized", 0) != 0;
    int32_t bv = br__ji(&g->j, acc, "bufferView", -1);
    br_str view = {0, 0};
    int32_t stride = 0;
    if (bv < 0) {
        if (bv == -2) return -1;   // absent: zeros
    } else if (!br__tf_view(g, bv, &view, &stride)) {
        return -1;
    }
    double off = br__jf(&g->j, acc, "byteOffset", 0);
    iz esize = (iz)nc * cs, st = stride ? stride : esize;
    if (off < 0 || (count > 0 && bv >= 0 && (iz)off + st * (count - 1) + esize > view.len)) return -1;
    float *f = outi ? 0 : BR__NEW(g->a, float, (iz)count * nc + 1);
    uint32_t *u = outi ? BR__NEW(g->a, uint32_t, (iz)count * nc + 1) : 0;
    if (!f && !u) return -1;
    for (int32_t i = 0; i < count && bv >= 0; i++) {
        uint8_t const *p = (uint8_t const *)view.data + (iz)off + st * i;
        for (int32_t k = 0; k < nc; k++, p += cs) {
            double v;
            switch (ct) {
            case 5120: { int8_t x = (int8_t)p[0]; v = norm ? BR__MAX(x / 127.0, -1.0) : x; break; }
            case 5121: v = norm ? p[0] / 255.0 : p[0]; break;
            case 5122: { int16_t x = (int16_t)(p[0] | p[1] << 8); v = norm ? BR__MAX(x / 32767.0, -1.0) : x; break; }
            case 5123: { uint16_t x = (uint16_t)(p[0] | p[1] << 8); v = norm ? x / 65535.0 : x; break; }
            case 5125: { uint32_t x = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; v = x; break; }
            default: { float x; memcpy(&x, p, 4); v = x; break; }
            }
            if (u) u[(iz)i * nc + k] = v >= 0 && v < 4294967296.0 ? (uint32_t)v : 0xffffffffu;
            else f[(iz)i * nc + k] = (float)v;
        }
    }
    if (out) *out = f;
    if (outi) *outi = u;
    return count;
}

static br_tex br__tf_tex(br__gl_tf *g, int32_t info, b32 srgb)
{
    br_tex none = {0};
    int32_t ti = br__ji(&g->j, info, "index", -1);
    if (ti < 0 || ti >= g->ntex) return none;
    if (g->tex[srgb][ti].id) return g->tex[srgb][ti];
    int32_t t = br__jat(&g->j, br__jget(&g->j, g->root, "textures"), ti);
    int32_t ii = br__ji(&g->j, t, "source", -1);
    int32_t im = br__jat(&g->j, br__jget(&g->j, g->root, "images"), ii);
    if (im < 0 || !g->io || !g->io->decode) return none;
    br_mark mk = br_save(g->a);
    br_str bytes = {0, 0};
    br_str uri = br__js(&g->j, im, "uri");
    int32_t bv = br__ji(&g->j, im, "bufferView", -1);
    int32_t stride;
    if (bv >= 0) br__tf_view(g, bv, &bytes, &stride);
    else if (uri.len > 5 && !memcmp(uri.data, "data:", 5)) {
        iz k = 0;
        while (k < uri.len && uri.data[k] != ',') k++;
        uint8_t *o = (uint8_t *)br_alloc(g->a, uri.len, 1);
        iz on = o && k < uri.len ? br__b64(uri.data + k + 1, uri.len - k - 1, o) : -1;
        if (on > 0) { bytes.data = (char const *)o; bytes.len = on; }
    } else if (uri.len && g->io->fetch) {
        if (!g->io->fetch(g->io->ctx, uri, g->a, &bytes)) bytes.len = 0;
    }
    br_texdata td;
    memset(&td, 0, sizeof td);
    if (bytes.len > 0 && g->io->decode(g->io->ctx, bytes, g->a, &td)) {
        td.srgb = srgb;
        g->tex[srgb][ti] = br_tex_make(g->e, &td);
        if (g->tex[srgb][ti].id && g->io->made) g->io->made(g->io->ctx, g->tex[srgb][ti]);
    } else {
        br__diag(g->e, BR_D_IMAGE, "glTF: an image could not be read or decoded");
    }
    br_reset(g->a, mk);
    return g->tex[srgb][ti];
}

static void br__tf_materials(br__gl_tf *g)
{
    int32_t arr = br__jget(&g->j, g->root, "materials");
    g->nmats = BR__MIN(br__jcount(&g->j, arr), 65535);
    g->mats = BR__NEW(g->a, br_mat, g->nmats + 1);
    if (!g->mats) { g->nmats = 0; return; }
    for (int32_t i = 0; i < g->nmats; i++) {
        int32_t m = br__jat(&g->j, arr, i);
        br_matdesc d = br_mat_defaults();
        int32_t pbr = br__jget(&g->j, m, "pbrMetallicRoughness");
        int32_t bc = br__jget(&g->j, pbr, "baseColorFactor");
        if (br__jcount(&g->j, bc) == 4)
            d.color = br__v4((float)br__jnumv(&g->j, br__jat(&g->j, bc, 0), 1), (float)br__jnumv(&g->j, br__jat(&g->j, bc, 1), 1),
                             (float)br__jnumv(&g->j, br__jat(&g->j, bc, 2), 1), (float)br__jnumv(&g->j, br__jat(&g->j, bc, 3), 1));
        d.metallic = (float)br__jf(&g->j, pbr, "metallicFactor", 1);
        d.roughness = (float)br__jf(&g->j, pbr, "roughnessFactor", 1);
        d.color_tex = br__tf_tex(g, br__jget(&g->j, pbr, "baseColorTexture"), 1);
        d.mr_tex = br__tf_tex(g, br__jget(&g->j, pbr, "metallicRoughnessTexture"), 0);
        int32_t nt = br__jget(&g->j, m, "normalTexture");
        d.normal_tex = br__tf_tex(g, nt, 0);
        d.normal_scale = (float)br__jf(&g->j, nt, "scale", 1);
        int32_t ot = br__jget(&g->j, m, "occlusionTexture");
        d.occlusion_tex = br__tf_tex(g, ot, 0);
        d.occlusion_strength = (float)br__jf(&g->j, ot, "strength", 1);
        d.emissive_tex = br__tf_tex(g, br__jget(&g->j, m, "emissiveTexture"), 1);
        int32_t ef = br__jget(&g->j, m, "emissiveFactor");
        if (br__jcount(&g->j, ef) == 3)
            d.emissive = br__v3((float)br__jnumv(&g->j, br__jat(&g->j, ef, 0), 0), (float)br__jnumv(&g->j, br__jat(&g->j, ef, 1), 0),
                                (float)br__jnumv(&g->j, br__jat(&g->j, ef, 2), 0));
        else if (d.emissive_tex.id) d.emissive = br__v3(1, 1, 1);
        int32_t ext = br__jget(&g->j, m, "extensions");
        d.emissive_strength = (float)br__jf(&g->j, br__jget(&g->j, ext, "KHR_materials_emissive_strength"), "emissiveStrength", 1);
        if (br__jget(&g->j, ext, "KHR_materials_unlit") >= 0) d.flags |= BR_MAT_UNLIT;
        br_str am = br__js(&g->j, m, "alphaMode");
        d.alpha = br__streq(am, "MASK") ? BR_MASK : br__streq(am, "BLEND") ? BR_BLEND : BR_OPAQUE;
        d.alpha_cutoff = (float)br__jf(&g->j, m, "alphaCutoff", 0.5);
        if (br__jf(&g->j, m, "doubleSided", 0) != 0) d.flags |= BR_MAT_DOUBLE_SIDED;
        g->mats[i] = br_mat_make(g->e, &d);
    }
}

static uint32_t br__lin_to_srgb8(float c)
{
    c = BR__CLAMP(c, 0.0f, 1.0f);
    c = c <= 0.0031308f ? c * 12.92f : 1.055f * powf(c, 1 / 2.4f) - 0.055f;
    return (uint32_t)(c * 255 + 0.5f);
}

static void br__tf_meshes(br__gl_tf *g)
{
    int32_t arr = br__jget(&g->j, g->root, "meshes");
    g->nmeshes = BR__MIN(br__jcount(&g->j, arr), 65535);
    g->prims = (void *)BR__NEW(g->a, void *, g->nmeshes + 1);
    g->nprims = BR__NEW(g->a, int32_t, g->nmeshes + 1);
    if (!g->prims || !g->nprims) { g->nmeshes = 0; return; }
    for (int32_t i = 0; i < g->nmeshes; i++) {
        int32_t pa = br__jget(&g->j, br__jat(&g->j, arr, i), "primitives");
        int32_t np = BR__MIN(br__jcount(&g->j, pa), 1024);
        g->prims[i] = (void *)BR__NEW(g->a, char, (iz)np * 8 + 8);
        if (!g->prims[i]) continue;
        for (int32_t k = 0; k < np; k++) {
            int32_t pr = br__jat(&g->j, pa, k);
            int32_t mode = br__ji(&g->j, pr, "mode", 4);
            if (mode != 4 && mode != 1) continue;
            int32_t at = br__jget(&g->j, pr, "attributes");
            br_mark mk = br_save(g->a);
            float *pos = 0, *nrm = 0, *tan = 0, *uv = 0, *col = 0;
            uint32_t *idx = 0;
            int32_t nv = br__tf_acc(g, br__ji(&g->j, at, "POSITION", -1), 3, &pos, 0);
            if (nv <= 0) { br_reset(g->a, mk); continue; }
            int32_t a2;
            if ((a2 = br__ji(&g->j, at, "NORMAL", -1)) >= 0 && br__tf_acc(g, a2, 3, &nrm, 0) != nv) nrm = 0;
            if ((a2 = br__ji(&g->j, at, "TANGENT", -1)) >= 0 && br__tf_acc(g, a2, 4, &tan, 0) != nv) tan = 0;
            if ((a2 = br__ji(&g->j, at, "TEXCOORD_0", -1)) >= 0 && br__tf_acc(g, a2, 2, &uv, 0) != nv) uv = 0;
            uint32_t *colors = 0;
            if ((a2 = br__ji(&g->j, at, "COLOR_0", -1)) >= 0) {
                int32_t acc = br__jat(&g->j, br__jget(&g->j, g->root, "accessors"), a2);
                int32_t nc = br__streq(br__js(&g->j, acc, "type"), "VEC3") ? 3 : 4;
                if (br__tf_acc(g, a2, nc, &col, 0) == nv && (colors = BR__NEW(g->a, uint32_t, nv))) {
                    for (int32_t v = 0; v < nv; v++) {
                        float const *c = col + (iz)v * nc;
                        uint32_t al = nc == 4 ? (uint32_t)(BR__CLAMP(c[3], 0.0f, 1.0f) * 255 + 0.5f) : 255;
                        colors[v] = br__lin_to_srgb8(c[0]) | br__lin_to_srgb8(c[1]) << 8 | br__lin_to_srgb8(c[2]) << 16 | al << 24;
                    }
                }
            }
            int32_t ni = 0, ia = br__ji(&g->j, pr, "indices", -1);
            if (ia >= 0) {
                ni = br__tf_acc(g, ia, 1, 0, &idx);
                if (ni < 0) { br_reset(g->a, mk); br__tfbad(g, "glTF: bad index accessor"); continue; }
            }
            br_meshdata md;
            memset(&md, 0, sizeof md);
            md.positions = (br_v3 const *)pos;
            md.normals = (br_v3 const *)nrm;
            md.tangents = (br_v4 const *)tan;
            md.uvs = (br_v2 const *)uv;
            md.colors = colors;
            md.nvertices = nv;
            md.indices = idx;
            md.nindices = ni;
            md.flags = mode == 1 ? BR_MESH_LINES : 0;
            br_mesh m = br_mesh_make(g->e, &md);
            br_reset(g->a, mk);
            if (!m.id) continue;
            int32_t mi = br__ji(&g->j, pr, "material", -1);
            int32_t *slot = (int32_t *)((char *)g->prims[i] + (iz)g->nprims[i] * 8);
            br_mesh *ms = (br_mesh *)slot;
            *ms = m;
            slot[1] = mi >= 0 && mi < g->nmats ? mi : -1;
            g->nprims[i]++;
        }
    }
}

int32_t br_gltf_load(br_engine *e, br_arena *scratch, br_str data, br_gltfio const *io, br_gltf *out)
{
    if (!e || !scratch || !out || !data.data) return 0;
    memset(out, 0, sizeof *out);
    br__gl_tf g;
    memset(&g, 0, sizeof g);
    g.e = e;
    g.a = scratch;
    g.io = io;
    br_str json = data, bin = {0, 0};
    uint8_t const *p = (uint8_t const *)data.data;
    if (data.len >= 12 && !memcmp(p, "glTF", 4)) {
        uint32_t ver = (uint32_t)p[4] | (uint32_t)p[5] << 8, len = (uint32_t)p[8] | (uint32_t)p[9] << 8 | (uint32_t)p[10] << 16 | (uint32_t)p[11] << 24;
        if (ver != 2 || len > (uint32_t)data.len || data.len < 20) { br__tfbad(&g, "glTF: bad GLB header"); return 0; }
        json.len = 0;
        for (iz at = 12; at + 8 <= (iz)len;) {
            uint32_t cl = (uint32_t)p[at] | (uint32_t)p[at + 1] << 8 | (uint32_t)p[at + 2] << 16 | (uint32_t)p[at + 3] << 24;
            if (cl > (uint32_t)(len - at - 8)) break;
            if (!memcmp(p + at + 4, "JSON", 4) && !json.len) { json.data = (char const *)p + at + 8; json.len = cl; }
            else if (!memcmp(p + at + 4, "BIN\0", 4) && !bin.len) { bin.data = (char const *)p + at + 8; bin.len = cl; }
            at += 8 + (iz)((cl + 3) & ~3u);
        }
    }
    g.root = br__json_parse(scratch, json, &g.j);
    if (g.root < 0 || g.j.v[g.root].type != BR__J_OBJ) { br__tfbad(&g, "glTF: the JSON does not parse"); return 0; }
    if (!br__tf_buffers(&g, bin)) return 0;
    g.ntex = BR__MIN(br__jcount(&g.j, br__jget(&g.j, g.root, "textures")), 65535);
    g.tex[0] = BR__NEW(scratch, br_tex, g.ntex + 1);
    g.tex[1] = BR__NEW(scratch, br_tex, g.ntex + 1);
    if (!g.tex[0] || !g.tex[1]) return 0;
    br__tf_materials(&g);
    br__tf_meshes(&g);
    // nodes: each made once, children linked by an explicit stack from
    // the scene's roots; a node reached twice (a cycle or a shared child)
    // is refused
    int32_t narr = br__jget(&g.j, g.root, "nodes");
    g.nnodes = BR__MIN(br__jcount(&g.j, narr), 1 << 20);
    g.nodes = BR__NEW(scratch, br_node, g.nnodes + 1);
    int32_t *jn = BR__NEW(scratch, int32_t, g.nnodes + 1);   // json value of node i
    int32_t *stack = BR__NEW(scratch, int32_t, 2 * g.nnodes + 2);
    if (!g.nodes || !jn || !stack) return 0;
    for (int32_t i = 0, c = g.j.v[narr >= 0 ? narr : 0].first; i < g.nnodes && c >= 0; i++, c = g.j.v[c].next) jn[i] = c;
    out->root = br_node_make(e, 0);
    int32_t scenes = br__jget(&g.j, g.root, "scenes");
    int32_t sc = br__jat(&g.j, scenes, BR__MAX(br__ji(&g.j, g.root, "scene", 0), 0));
    int32_t roots = br__jget(&g.j, sc, "nodes");
    int32_t top = 0;
    for (int32_t r = br__jcount(&g.j, roots) - 1; r >= 0; r--) {
        int32_t ni = (int32_t)br__jnumv(&g.j, br__jat(&g.j, roots, r), -1);
        if (ni >= 0 && ni < g.nnodes && top < 2 * g.nnodes) { stack[top++] = ni; stack[top++] = -1; }
    }
    if (sc < 0) for (int32_t i = g.nnodes - 1; i >= 0; i--) { stack[top++] = i; stack[top++] = -1; }   // no scene: all (roots only made once)
    int32_t made = 0;
    while (top > 0) {
        int32_t parent = stack[--top], ni = stack[--top];
        if (g.nodes[ni].id) continue;   // seen
        int32_t jv = jn[ni];
        br_nodedesc d;
        memset(&d, 0, sizeof d);
        d.parent = parent >= 0 ? g.nodes[parent] : out->root;
        int32_t t = br__jget(&g.j, jv, "translation"), rr = br__jget(&g.j, jv, "rotation"), s = br__jget(&g.j, jv, "scale"), mm = br__jget(&g.j, jv, "matrix");
        if (br__jcount(&g.j, t) == 3) d.position = br__v3((float)br__jnumv(&g.j, br__jat(&g.j, t, 0), 0), (float)br__jnumv(&g.j, br__jat(&g.j, t, 1), 0), (float)br__jnumv(&g.j, br__jat(&g.j, t, 2), 0));
        if (br__jcount(&g.j, rr) == 4) d.rotation = br__v4((float)br__jnumv(&g.j, br__jat(&g.j, rr, 0), 0), (float)br__jnumv(&g.j, br__jat(&g.j, rr, 1), 0), (float)br__jnumv(&g.j, br__jat(&g.j, rr, 2), 0), (float)br__jnumv(&g.j, br__jat(&g.j, rr, 3), 1));
        if (br__jcount(&g.j, s) == 3) d.scale = br__v3((float)br__jnumv(&g.j, br__jat(&g.j, s, 0), 1), (float)br__jnumv(&g.j, br__jat(&g.j, s, 1), 1), (float)br__jnumv(&g.j, br__jat(&g.j, s, 2), 1));
        if (br__jcount(&g.j, mm) == 16) {
            float m[16];
            for (int k = 0; k < 16; k++) m[k] = (float)br__jnumv(&g.j, br__jat(&g.j, mm, k), 0);
            br_v3 c0 = br__v3(m[0], m[1], m[2]), c1 = br__v3(m[4], m[5], m[6]), c2 = br__v3(m[8], m[9], m[10]);
            float sx = br__len(c0), sy = br__len(c1), sz = br__len(c2);
            if (br__dot(br__cross(c0, c1), c2) < 0) sx = -sx;
            d.position = br__v3(m[12], m[13], m[14]);
            d.scale = br__v3(sx, sy, sz);
            if (sx != 0 && sy != 0 && sz != 0)
                d.rotation = br_look_rotation(br__mul(c2, -1 / sz), br__mul(c1, 1 / sy));
        }
        int32_t mi = br__ji(&g.j, jv, "mesh", -1);
        b32 one = mi >= 0 && mi < g.nmeshes && g.nprims[mi] == 1;
        if (one) {
            int32_t *slot = (int32_t *)g.prims[mi];
            d.mesh = *(br_mesh *)slot;
            if (slot[1] >= 0) d.mat = g.mats[slot[1]];
        }
        g.nodes[ni] = br_node_make(e, &d);
        if (!g.nodes[ni].id) { br__tfbad(&g, "glTF: out of nodes"); break; }
        made++;
        if (mi >= 0 && mi < g.nmeshes && !one) {
            for (int32_t k = 0; k < g.nprims[mi]; k++) {
                int32_t *slot = (int32_t *)((char *)g.prims[mi] + (iz)k * 8);
                br_nodedesc pd;
                memset(&pd, 0, sizeof pd);
                pd.parent = g.nodes[ni];
                pd.mesh = *(br_mesh *)slot;
                if (slot[1] >= 0) pd.mat = g.mats[slot[1]];
                br_node_make(e, &pd);
            }
        }
        int32_t ch = br__jget(&g.j, jv, "children");
        for (int32_t c = br__jcount(&g.j, ch) - 1; c >= 0; c--) {
            int32_t ci = (int32_t)br__jnumv(&g.j, br__jat(&g.j, ch, c), -1);
            if (ci < 0 || ci >= g.nnodes || g.nodes[ci].id) continue;
            if (top + 2 > 2 * g.nnodes + 2) break;
            stack[top++] = ci;
            stack[top++] = ni;
        }
    }
    // animations: translation, rotation and scale channels, as paths
    int32_t anims = br__jget(&g.j, g.root, "animations");
    int32_t na = BR__MIN(br__jcount(&g.j, anims), 256);
    out->anims = (br_anim *)br__heap_alloc(e->arena, &e->heap, (iz)(na + 1) * 4);
    for (int32_t ai = 0; ai < na && out->anims; ai++) {
        int32_t an = br__jat(&g.j, anims, ai), chans = br__jget(&g.j, an, "channels"), samps = br__jget(&g.j, an, "samplers");
        int32_t nch = BR__MIN(br__jcount(&g.j, chans), 4096);
        int32_t s = br__pool_take(&e->anims);
        if (s < 0) { br__diag(e, BR_D_FULL, "glTF: too many animations"); break; }
        br__anim *A = &e->animv[s];
        A->ch = (br__achan *)br__heap_alloc(e->arena, &e->heap, (iz)(nch + 1) * (iz)sizeof(br__achan));
        A->cap = nch;
        A->nch = 0;
        A->length = 0;
        for (int32_t c = 0; c < nch && A->ch; c++) {
            int32_t cv = br__jat(&g.j, chans, c), tg = br__jget(&g.j, cv, "target");
            int32_t node = br__ji(&g.j, tg, "node", -1), sp = br__jat(&g.j, samps, br__ji(&g.j, cv, "sampler", -1));
            br_str path = br__js(&g.j, tg, "path");
            int32_t chn = br__streq(path, "translation") ? BR_POS : br__streq(path, "rotation") ? BR_ROT : br__streq(path, "scale") ? BR_SCALE : -1;
            if (chn < 0 || node < 0 || node >= g.nnodes || !g.nodes[node].id || sp < 0) continue;
            br_str in = br__js(&g.j, sp, "interpolation");
            int32_t interp = br__streq(in, "STEP") ? 1 : br__streq(in, "CUBICSPLINE") ? 2 : 0;
            br_mark mk = br_save(scratch);
            float *tm = 0, *val = 0;
            int32_t nk = br__tf_acc(&g, br__ji(&g.j, sp, "input", -1), 1, &tm, 0);
            int32_t comp = chn == BR_ROT ? 4 : 3;
            int32_t nv = br__tf_acc(&g, br__ji(&g.j, sp, "output", -1), comp, &val, 0);
            int32_t per = interp == 2 ? 3 : 1;
            b32 ok = nk > 0 && nv == nk * per;
            for (int32_t k = 1; ok && k < nk; k++) ok = tm[k] >= tm[k - 1];
            int32_t stride = interp == 2 ? 12 : 4;
            int32_t keys = ok ? br__keys_take(e, nk * (1 + stride)) : -1;
            if (keys >= 0) {
                float *dst = e->keys + keys;
                float t0 = tm[0];
                for (int32_t k = 0; k < nk; k++) dst[k] = tm[k] - BR__MIN(t0, 0.0f);
                for (int32_t k = 0; k < nk * per; k++) {
                    float *o = dst + nk + (iz)k * 4;
                    for (int q = 0; q < 4; q++) o[q] = q < comp ? val[(iz)k * comp + q] : 0;
                }
                br__achan *ac = &A->ch[A->nch++];
                ac->node = br__slot(&e->nodes, g.nodes[node].id);
                ac->ch = chn;
                ac->interp = interp;
                ac->nkeys = nk;
                ac->keys = keys;
                A->length = BR__MAX(A->length, dst[nk - 1]);
            }
            br_reset(scratch, mk);
        }
        out->anims[out->nanims++].id = br__handle(&e->anims, s);
    }
    br_update(e, e->now);
    br_node_bounds(e, out->root, &out->lo, &out->hi);
    out->nnodes = made;
    // what was made, kept in the engine for br_gltf_drop
    int32_t nm = 0, nt = 0;
    for (int32_t i = 0; i < g.nmeshes; i++) nm += g.nprims ? g.nprims[i] : 0;
    for (int32_t i = 0; i < g.ntex; i++) nt += (g.tex[0][i].id != 0) + (g.tex[1][i].id != 0);
    out->meshes = (br_mesh *)br__heap_alloc(e->arena, &e->heap, (iz)(nm + 1) * 4);
    out->materials = (br_mat *)br__heap_alloc(e->arena, &e->heap, (iz)(g.nmats + 1) * 4);
    out->textures = (br_tex *)br__heap_alloc(e->arena, &e->heap, (iz)(nt + 1) * 4);
    if (out->meshes)
        for (int32_t i = 0; i < g.nmeshes; i++)
            for (int32_t k = 0; k < g.nprims[i]; k++) out->meshes[out->nmeshes++] = *(br_mesh *)((char *)g.prims[i] + (iz)k * 8);
    if (out->materials)
        for (int32_t i = 0; i < g.nmats; i++) out->materials[out->nmaterials++] = g.mats[i];
    if (out->textures)
        for (int32_t i = 0; i < g.ntex; i++)
            for (int k = 0; k < 2; k++)
                if (g.tex[k][i].id) out->textures[out->ntextures++] = g.tex[k][i];
    if (!out->meshes || !out->materials || !out->textures) br__tfbad(&g, "glTF: out of memory for the lists of what was made");
    return !g.bad;
}

void br_gltf_drop(br_engine *e, br_gltf *g)
{
    if (!e || !g) return;
    br_node_drop(e, g->root);
    for (int32_t i = 0; i < g->nanims && g->anims; i++) br_anim_drop(e, g->anims[i]);
    for (int32_t i = 0; i < g->nmeshes && g->meshes; i++) br_mesh_drop(e, g->meshes[i]);
    for (int32_t i = 0; i < g->nmaterials && g->materials; i++) br_mat_drop(e, g->materials[i]);
    for (int32_t i = 0; i < g->ntextures && g->textures; i++) br_tex_drop(e, g->textures[i]);
    // the arrays were made with one spare entry each
    br__heap_free(&e->heap, g->anims, (iz)(g->nanims + 1) * 4);
    br__heap_free(&e->heap, g->meshes, (iz)(g->nmeshes + 1) * 4);
    br__heap_free(&e->heap, g->materials, (iz)(g->nmaterials + 1) * 4);
    br__heap_free(&e->heap, g->textures, (iz)(g->ntextures + 1) * 4);
    memset(g, 0, sizeof *g);
}

// ======================================================================
// Hosted layer
// ======================================================================
#ifdef BRAYER_HOSTED
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <time.h>
#include <dlfcn.h>
#include <unistd.h>

static void *br__hostgrow(void *ctx, iz *size)
{
    iz want = *size, block = (iz)(uintptr_t)ctx;
    if (want < block) want = block;
    void *p = malloc((size_t)want);
    if (p) *size = want;
    return p;
}

static void br__hostdrop(void *ctx, void *p, iz size)
{
    (void)ctx;
    (void)size;
    free(p);
}

br_arena br_newarena(ptrdiff_t blocksize)
{
    br_arena a;
    memset(&a, 0, sizeof a);
    a.grow = br__hostgrow;
    a.drop = br__hostdrop;
    a.ctx = (void *)(uintptr_t)(blocksize > 4096 ? blocksize : 4096);
    return a;
}

double br_hostclock(void *ctx)
{
    (void)ctx;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

void br_hostsleep(double s)
{
    if (!(s > 0)) return;
    if (s > 3600) s = 3600;
    struct timespec t;
    t.tv_sec = (time_t)s;
    t.tv_nsec = (long)((s - (double)t.tv_sec) * 1e9);
    nanosleep(&t, 0);
}

br_str br_readfile(br_arena *a, char const *path)
{
    br_str r = {0, 0};
    FILE *f = fopen(path, "rb");
    if (!f) return r;
    if (fseek(f, 0, SEEK_END) == 0) {
        long n = ftell(f);
        if (n >= 0 && fseek(f, 0, SEEK_SET) == 0) {
            char *p = (char *)br_alloc(a, (iz)n + 1, 16);
            if (p && fread(p, 1, (size_t)n, f) == (size_t)n) {
                r.data = p;
                r.len = (iz)n;
            }
        }
    }
    fclose(f);
    return r;
}

int32_t br_writefile(char const *path, br_str s)
{
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    b32 ok = fwrite(s.data, 1, (size_t)s.len, f) == (size_t)s.len;
    ok &= !fclose(f);
    return ok;
}

// ---- Headless OpenGL: EGL surfaceless, loaded at run time ---------------

typedef void *br__EGLDisplay;
typedef br_glfn (*br__eglproc)(char const *);

// dlsym's object pointer as a function pointer: POSIX guarantees they are
// the same size and representation; copied, not cast (ISO C forbids the
// cast).
static br_glfn br__dlfn(void *lib, char const *name)
{
    void *p = dlsym(lib, name);
    br_glfn f;
    memcpy(&f, &p, sizeof f);
    return f;
}
static void *br__egl_lib;
static br__eglproc br__egl_getproc;
static void *br__egl_dpy, *br__egl_ctx;
static unsigned (*br__egl_cur)(void *, void *, void *, void *);
static char const *br__renderer;

static br_glfn br__hostglproc(void *ctx, char const *name)
{
    (void)ctx;
    return br__egl_getproc ? br__egl_getproc(name) : 0;
}

br_glproc br_hostgl(void)
{
    if (br__egl_getproc && br__renderer) return br__hostglproc;
    br__egl_lib = dlopen("libEGL.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!br__egl_lib) return 0;
    br__egl_getproc = (br__eglproc)br__dlfn(br__egl_lib, "eglGetProcAddress");
    if (!br__egl_getproc) return 0;
    typedef br__EGLDisplay (*getpd)(unsigned, void *, int32_t const *);
    typedef unsigned (*init_t)(br__EGLDisplay, int32_t *, int32_t *);
    typedef unsigned (*bind_t)(unsigned);
    typedef void *(*ctx_t)(br__EGLDisplay, void *, void *, int32_t const *);
    typedef unsigned (*cur_t)(br__EGLDisplay, void *, void *, void *);
    getpd gpd = (getpd)br__egl_getproc("eglGetPlatformDisplayEXT");
    init_t init = (init_t)br__dlfn(br__egl_lib, "eglInitialize");
    bind_t bind = (bind_t)br__dlfn(br__egl_lib, "eglBindAPI");
    ctx_t mk = (ctx_t)br__dlfn(br__egl_lib, "eglCreateContext");
    cur_t cur = (cur_t)br__dlfn(br__egl_lib, "eglMakeCurrent");
    if (!gpd || !init || !bind || !mk || !cur) return 0;
    // EGL_PLATFORM_SURFACELESS_MESA: no display server, no window
    br__EGLDisplay d = gpd(0x31DD, 0, 0);
    int32_t ma = 0, mi = 0;
    if (!d || !init(d, &ma, &mi)) return 0;
    if (!bind(0x30A2)) return 0;   // EGL_OPENGL_API
    int32_t attr[] = {0x3098, 4, 0x30FB, 5, 0x30FD, 1, 0x3038};   // 4.5 core
    void *c = mk(d, 0, 0, attr);
    if (!c || !cur(d, 0, 0, c)) return 0;
    br__egl_dpy = d;
    br__egl_ctx = c;
    br__egl_cur = cur;
    typedef unsigned char const *(*gs_t)(unsigned);
    gs_t gs = (gs_t)br__egl_getproc("glGetString");
    br__renderer = gs ? (char const *)gs(0x1F01) : "?";
    return br__hostglproc;
}

char const *br_hostgl_renderer(void) { return br__renderer ? br__renderer : ""; }

int32_t br_hostgl_current(br_engine *e)
{
    if (!br__egl_cur || !br__egl_ctx || !br__egl_cur(br__egl_dpy, 0, 0, br__egl_ctx)) return 0;
    return e && e->gl ? br__gl_here(e, "br_hostgl_current") : 1;
}

// ---- Workers on pthreads ---------------------------------------------------

typedef struct {
    pthread_t       th[64];
    int32_t         n;
    pthread_mutex_t mu;
    pthread_cond_t  go, done;
    uint64_t        gen;
    void          (*job)(void *, int32_t, int32_t);
    void           *arg;
    int32_t         count, next, finished;
    br_workers      w;
} br__pool_t;

static br__pool_t br__tp;

static void br__tp_work(br__pool_t *p, int32_t w)
{
    for (;;) {
        int32_t i = __atomic_fetch_add(&p->next, 1, __ATOMIC_ACQ_REL);
        if (i >= p->count) break;
        p->job(p->arg, i, w);
        __atomic_fetch_add(&p->finished, 1, __ATOMIC_ACQ_REL);
    }
}

static void *br__tp_main(void *arg)
{
    int32_t w = (int32_t)(intptr_t)arg;
    br__pool_t *p = &br__tp;
    uint64_t seen = 0;
    for (;;) {
        pthread_mutex_lock(&p->mu);
        while (p->gen == seen) pthread_cond_wait(&p->go, &p->mu);
        seen = p->gen;
        pthread_mutex_unlock(&p->mu);
        br__tp_work(p, w);
        pthread_mutex_lock(&p->mu);
        pthread_cond_signal(&p->done);
        pthread_mutex_unlock(&p->mu);
    }
    return 0;
}

static void br__tp_run(void *ctx, int32_t n, void (*job)(void *, int32_t, int32_t), void *arg)
{
    br__pool_t *p = (br__pool_t *)ctx;
    pthread_mutex_lock(&p->mu);
    p->job = job;
    p->arg = arg;
    p->count = n;
    p->next = 0;
    p->finished = 0;
    p->gen++;
    pthread_cond_broadcast(&p->go);
    pthread_mutex_unlock(&p->mu);
    br__tp_work(p, p->n);   // the caller works too, as worker n
    pthread_mutex_lock(&p->mu);
    while (__atomic_load_n(&p->finished, __ATOMIC_ACQUIRE) < n) pthread_cond_wait(&p->done, &p->mu);
    pthread_mutex_unlock(&p->mu);
}

br_workers const *br_hostthreads(int32_t n)
{
    br__pool_t *p = &br__tp;
    if (p->w.run) return &p->w;
    if (n <= 0) {
        long c = sysconf(_SC_NPROCESSORS_ONLN);
        n = c > 1 ? (int32_t)c - 1 : 1;
    }
    n = BR__CLAMP(n, 1, 63);
    pthread_mutex_init(&p->mu, 0);
    pthread_cond_init(&p->go, 0);
    pthread_cond_init(&p->done, 0);
    for (int32_t i = 0; i < n; i++)
        if (!pthread_create(&p->th[i], 0, br__tp_main, (void *)(intptr_t)i)) p->n++;
    p->w.run = br__tp_run;
    p->w.ctx = p;
    p->w.nworkers = p->n + 1;
    return &p->w;
}

// ---- PNG ----------------------------------------------------------------

static uint32_t br__crc_table[256];

static uint32_t br__crc(uint32_t c, uint8_t const *p, iz n)
{
    if (!br__crc_table[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t k = i;
            for (int j = 0; j < 8; j++) k = (k & 1) ? 0xedb88320u ^ (k >> 1) : k >> 1;
            br__crc_table[i] = k;
        }
    c = ~c;
    for (iz i = 0; i < n; i++) c = br__crc_table[(c ^ p[i]) & 255] ^ (c >> 8);
    return ~c;
}

static void br__be32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }

// Deflate for the PNG writer: one fixed-Huffman block, matches found
// through a hash of the next three bytes (one candidate, the latest).
typedef struct { uint8_t *p; iz n, cap; uint32_t bits; int nb; } br__bw;

static void br__put(br__bw *w, uint32_t v, int n)   // LSB first
{
    w->bits |= v << w->nb;
    w->nb += n;
    while (w->nb >= 8) {
        if (w->n < w->cap) w->p[w->n] = (uint8_t)w->bits;
        w->n++;
        w->bits >>= 8;
        w->nb -= 8;
    }
}

static void br__puth(br__bw *w, uint32_t code, int n)   // Huffman codes, MSB first
{
    uint32_t r = 0;
    for (int i = 0; i < n; i++) r |= ((code >> i) & 1) << (n - 1 - i);
    br__put(w, r, n);
}

static void br__lit(br__bw *w, int c)
{
    if (c < 144) br__puth(w, 0x30 + (uint32_t)c, 8);
    else if (c < 256) br__puth(w, 0x190 + (uint32_t)(c - 144), 9);
    else if (c < 280) br__puth(w, (uint32_t)(c - 256), 7);
    else br__puth(w, 0xc0 + (uint32_t)(c - 280), 8);
}

static void br__match(br__bw *w, int len, int dist)
{
    static int16_t const lb[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static int8_t const le[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static int16_t const db[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static int8_t const de[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    int li = 28;
    while (lb[li] > len) li--;
    br__lit(w, 257 + li);
    br__put(w, (uint32_t)(len - lb[li]), le[li]);
    int di = 29;
    while (db[di] > dist) di--;
    br__puth(w, (uint32_t)di, 5);
    br__put(w, (uint32_t)(dist - db[di]), de[di]);
}

static iz br__deflate(uint8_t const *in, iz n, uint8_t *out, iz cap)
{
    br__bw w = {out, 0, cap, 0, 0};
    br__put(&w, 1, 1);   // final block
    br__put(&w, 1, 2);   // fixed Huffman
    enum { HB = 15 };
    int32_t *head = (int32_t *)malloc(sizeof(int32_t) << HB);
    if (!head) return -1;
    for (int32_t k = 0; k < (1 << HB); k++) head[k] = -1;
    iz i = 0;
    while (i < n) {
        int best = 0, bd = 0;
        if (i + 3 <= n) {
            uint32_t h = ((uint32_t)in[i] << 16 | (uint32_t)in[i + 1] << 8 | in[i + 2]) * 2654435761u >> (32 - HB);
            int32_t c = head[h];
            head[h] = (int32_t)i;
            if (c >= 0 && i - c <= 32768) {
                int len = 0, lim = (int)BR__MIN(258, n - i);
                while (len < lim && in[c + len] == in[i + len]) len++;
                if (len >= 3) { best = len; bd = (int)(i - c); }
            }
        }
        if (best) {
            br__match(&w, best, bd);
            for (iz k = 1; k < best && i + k + 3 <= n; k++) {
                uint32_t h = ((uint32_t)in[i + k] << 16 | (uint32_t)in[i + k + 1] << 8 | in[i + k + 2]) * 2654435761u >> (32 - HB);
                head[h] = (int32_t)(i + k);
            }
            i += best;
        } else {
            br__lit(&w, in[i++]);
        }
    }
    br__lit(&w, 256);
    br__put(&w, 0, 7);   // flush
    free(head);
    return w.n <= cap ? w.n : -1;
}

// Each row filtered by "up" (good for pictures), deflated with fixed codes.
int32_t br_writepng(char const *path, int32_t w, int32_t h, uint8_t const *rgba)
{
    if (w <= 0 || h <= 0 || !rgba) return 0;
    iz stride = (iz)w * 4 + 1, raw = stride * h;
    uint8_t *f = (uint8_t *)malloc((size_t)raw);
    iz zcap = raw + raw / 4 + 1024;
    uint8_t *b = (uint8_t *)malloc((size_t)(zcap + 64));
    if (!f || !b) { free(f); free(b); return 0; }
    for (int32_t y = 0; y < h; y++) {
        uint8_t *o = f + y * stride;
        uint8_t const *r = rgba + (iz)y * w * 4, *u = y ? r - (iz)w * 4 : 0;
        o[0] = u ? 2 : 0;
        for (iz k = 0; k < (iz)w * 4; k++) o[1 + k] = (uint8_t)(r[k] - (u ? u[k] : 0));
    }
    uint8_t *p = b;
    memcpy(p, "\x89PNG\r\n\x1a\n", 8); p += 8;
    br__be32(p, 13); memcpy(p + 4, "IHDR", 4);
    br__be32(p + 8, (uint32_t)w); br__be32(p + 12, (uint32_t)h);
    p[16] = 8; p[17] = 6; p[18] = 0; p[19] = 0; p[20] = 0;
    br__be32(p + 21, br__crc(0, p + 4, 17)); p += 25;
    uint8_t *z = p + 8;
    z[0] = 0x78; z[1] = 0x01;
    iz dn = br__deflate(f, raw, z + 2, zcap - 2 - (iz)(z - b) - 64);
    if (dn < 0) { free(f); free(b); return 0; }
    uint32_t s1 = 1, s2 = 0;
    for (iz k = 0; k < raw; k++) { s1 = (s1 + f[k]) % 65521; s2 = (s2 + s1) % 65521; }
    br__be32(z + 2 + dn, s2 << 16 | s1);
    iz zlen = 2 + dn + 4;
    br__be32(p, (uint32_t)zlen); memcpy(p + 4, "IDAT", 4);
    br__be32(p + 8 + zlen, br__crc(0, p + 4, zlen + 4));
    p += 12 + zlen;
    br__be32(p, 0); memcpy(p + 4, "IEND", 4); br__be32(p + 8, br__crc(0, p + 4, 4)); p += 12;
    br_str s = {(char const *)b, (iz)(p - b)};
    int32_t ok = br_writefile(path, s);
    free(f);
    free(b);
    return ok;
}


// Inflate (RFC 1951): canonical Huffman codes decoded by counts, every
// read bounds-checked, output into a buffer of known size.
//
// This inflate is derived from puff.c by Mark Adler, and is an altered
// version of it (rewritten in brayer's style: bit reader, error handling
// by return values, bounds on output, names). It is distributed under
// puff's license, which is kept here as it requires:
//
//   Copyright (C) 2002-2013 Mark Adler, all rights reserved
//   version 2.3, 21 Jan 2013
//
//   This software is provided 'as-is', without any express or implied
//   warranty.  In no event will the author be held liable for any damages
//   arising from the use of this software.
//
//   Permission is granted to anyone to use this software for any purpose,
//   including commercial applications, and to alter it and redistribute it
//   freely, subject to the following restrictions:
//
//   1. The origin of this software must not be misrepresented; you must not
//      claim that you wrote the original software. If you use this software
//      in a product, an acknowledgment in the product documentation would be
//      appreciated but is not required.
//   2. Altered source versions must be plainly marked as such, and must not be
//      misrepresented as being the original software.
//   3. This notice may not be removed or altered from any source distribution.
//
//   Mark Adler    madler@alumni.caltech.edu
//
// (End of the part under puff's license: br__inf through br__inflate.)
typedef struct {
    uint8_t const *in;
    iz inlen, inpos;
    uint32_t bitbuf;
    int32_t bitcnt;
    uint8_t *out;
    iz outlen, outpos;
    b32 bad;
} br__inf;

static int32_t br__bits(br__inf *s, int32_t need)
{
    uint32_t v = s->bitbuf;
    while (s->bitcnt < need) {
        if (s->inpos >= s->inlen) { s->bad = 1; return 0; }
        v |= (uint32_t)s->in[s->inpos++] << s->bitcnt;
        s->bitcnt += 8;
    }
    s->bitbuf = v >> need;
    s->bitcnt -= need;
    return (int32_t)(v & ((1u << need) - 1));
}

typedef struct { int16_t count[16]; int16_t symbol[320]; } br__huff;

static int32_t br__decode(br__inf *s, br__huff const *h)
{
    int32_t code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
        code |= br__bits(s, 1);
        if (s->bad) return -1;
        int32_t count = h->count[len];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    s->bad = 1;
    return -1;
}

// 0 when complete, >0 incomplete (allowed for single codes), <0 over-subscribed.
static int32_t br__construct(br__huff *h, int16_t const *length, int32_t n)
{
    for (int len = 0; len < 16; len++) h->count[len] = 0;
    for (int32_t s = 0; s < n; s++) h->count[length[s]]++;
    if (h->count[0] == n) return 0;
    int32_t left = 1;
    for (int len = 1; len < 16; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0) return left;
    }
    int16_t offs[16];
    offs[1] = 0;
    for (int len = 1; len < 15; len++) offs[len + 1] = (int16_t)(offs[len] + h->count[len]);
    for (int32_t s = 0; s < n; s++)
        if (length[s] != 0) h->symbol[offs[length[s]]++] = (int16_t)s;
    return left;
}

static b32 br__codes(br__inf *s, br__huff const *lc, br__huff const *dc)
{
    static int16_t const lbase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static int16_t const lext[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static int16_t const dbase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static int16_t const dext[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    for (;;) {
        int32_t sym = br__decode(s, lc);
        if (sym < 0 || s->bad) return 0;
        if (sym < 256) {
            if (s->outpos >= s->outlen) return 0;
            s->out[s->outpos++] = (uint8_t)sym;
        } else if (sym == 256) {
            return 1;
        } else {
            sym -= 257;
            if (sym >= 29) return 0;
            int32_t len = lbase[sym] + br__bits(s, lext[sym]);
            int32_t ds = br__decode(s, dc);
            if (ds < 0 || ds >= 30 || s->bad) return 0;
            iz dist = dbase[ds] + br__bits(s, dext[ds]);
            if (s->bad || dist > s->outpos || len > s->outlen - s->outpos) return 0;
            for (int32_t k = 0; k < len; k++, s->outpos++) s->out[s->outpos] = s->out[s->outpos - dist];
        }
    }
}

static b32 br__inflate(br__inf *s)
{
    br__huff lc, dc;
    int16_t len[320];
    int last;
    do {
        last = br__bits(s, 1);
        int type = br__bits(s, 2);
        if (s->bad) return 0;
        if (type == 0) {
            s->bitbuf = 0;
            s->bitcnt = 0;
            if (s->inpos + 4 > s->inlen) return 0;
            iz n = s->in[s->inpos] | s->in[s->inpos + 1] << 8;
            iz nn = s->in[s->inpos + 2] | s->in[s->inpos + 3] << 8;
            s->inpos += 4;
            if (n != (~nn & 0xffff) || n > s->inlen - s->inpos || n > s->outlen - s->outpos) return 0;
            memcpy(s->out + s->outpos, s->in + s->inpos, (size_t)n);
            s->outpos += n;
            s->inpos += n;
        } else if (type == 1) {
            int32_t i = 0;
            for (; i < 144; i++) len[i] = 8;
            for (; i < 256; i++) len[i] = 9;
            for (; i < 280; i++) len[i] = 7;
            for (; i < 288; i++) len[i] = 8;
            br__construct(&lc, len, 288);
            for (i = 0; i < 30; i++) len[i] = 5;
            br__construct(&dc, len, 30);
            if (!br__codes(s, &lc, &dc)) return 0;
        } else if (type == 2) {
            static uint8_t const order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            int32_t nlen = br__bits(s, 5) + 257, ndist = br__bits(s, 5) + 1, ncode = br__bits(s, 4) + 4;
            if (s->bad || nlen > 286 || ndist > 30) return 0;
            int32_t i = 0;
            for (; i < ncode; i++) len[order[i]] = (int16_t)br__bits(s, 3);
            for (; i < 19; i++) len[order[i]] = 0;
            if (s->bad || br__construct(&lc, len, 19) != 0) return 0;
            for (i = 0; i < nlen + ndist;) {
                int32_t sym = br__decode(s, &lc);
                if (sym < 0 || s->bad) return 0;
                if (sym < 16) {
                    len[i++] = (int16_t)sym;
                } else {
                    int16_t v = 0;
                    int32_t rep;
                    if (sym == 16) {
                        if (i == 0) return 0;
                        v = len[i - 1];
                        rep = 3 + br__bits(s, 2);
                    } else if (sym == 17) {
                        rep = 3 + br__bits(s, 3);
                    } else {
                        rep = 11 + br__bits(s, 7);
                    }
                    if (s->bad || i + rep > nlen + ndist) return 0;
                    while (rep--) len[i++] = v;
                }
            }
            if (len[256] == 0) return 0;
            int32_t e1 = br__construct(&lc, len, nlen);
            if (e1 < 0 || (e1 > 0 && nlen - lc.count[0] != 1)) return 0;
            int32_t e2 = br__construct(&dc, len + nlen, ndist);
            if (e2 < 0 || (e2 > 0 && ndist - dc.count[0] != 1)) return 0;
            if (!br__codes(s, &lc, &dc)) return 0;
        } else {
            return 0;
        }
    } while (!last);
    return 1;
}

static uint32_t br__rd32(uint8_t const *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

int32_t br_png_decode(br_arena *a, br_str png, br_texdata *out)
{
    uint8_t const *p = (uint8_t const *)png.data;
    iz n = png.len;
    if (!a || !out || !p || n < 8 + 25 || memcmp(p, "\x89PNG\r\n\x1a\n", 8)) return 0;
    br_mark mk = br_save(a);
    uint32_t w = 0, h = 0;
    int depth = 0, ctype = 0, interlace = 0;
    uint8_t pal[256][4];
    int32_t npal = 0, haskey = 0;
    uint16_t key[3] = {0, 0, 0};
    memset(pal, 255, sizeof pal);
    // the IDAT chunks, gathered
    iz zcap = 0, zlen = 0;
    uint32_t w0 = 0, h0 = 0;
    for (iz at = 8; at + 12 <= n;) {
        uint32_t len = br__rd32(p + at);
        if (len > (uint32_t)(n - at - 12)) break;
        if (!memcmp(p + at + 4, "IDAT", 4)) zcap += len;
        if (!memcmp(p + at + 4, "IHDR", 4) && len >= 13) { w0 = br__rd32(p + at + 8); h0 = br__rd32(p + at + 12); }
        at += 12 + (iz)len;
    }
    if (w0 == 0 || h0 == 0 || w0 > 16384 || h0 > 16384) return 0;
    // the result first, kept; the work after it, given back at the end
    uint8_t *rgba = (uint8_t *)br_alloc(a, (iz)w0 * h0 * 4, 16);
    if (!rgba) return 0;
    br_mark work = br_save(a);
    uint8_t *z = (uint8_t *)br_alloc(a, zcap + 1, 1);
    if (!z) { br_reset(a, mk); return 0; }
    b32 seen_ihdr = 0;
    for (iz at = 8; at + 12 <= n;) {
        uint32_t len = br__rd32(p + at);
        if (len > (uint32_t)(n - at - 12)) break;
        uint8_t const *c = p + at + 8;
        if (!memcmp(p + at + 4, "IHDR", 4) && len >= 13) {
            w = br__rd32(c);
            h = br__rd32(c + 4);
            depth = c[8];
            ctype = c[9];
            interlace = c[12];
            seen_ihdr = 1;
        } else if (!memcmp(p + at + 4, "PLTE", 4)) {
            npal = (int32_t)BR__MIN(len / 3, 256u);
            for (int32_t i = 0; i < npal; i++) { pal[i][0] = c[3 * i]; pal[i][1] = c[3 * i + 1]; pal[i][2] = c[3 * i + 2]; }
        } else if (!memcmp(p + at + 4, "tRNS", 4)) {
            if (ctype == 3) for (uint32_t i = 0; i < len && i < 256; i++) pal[i][3] = c[i];
            else if (ctype == 0 && len >= 2) { haskey = 1; key[0] = (uint16_t)(c[0] << 8 | c[1]); }
            else if (ctype == 2 && len >= 6) { haskey = 1; for (int k = 0; k < 3; k++) key[k] = (uint16_t)(c[2 * k] << 8 | c[2 * k + 1]); }
        } else if (!memcmp(p + at + 4, "IDAT", 4)) {
            memcpy(z + zlen, c, len);
            zlen += len;
        } else if (!memcmp(p + at + 4, "IEND", 4)) {
            break;
        }
        at += 12 + (iz)len;
    }
    int ch = ctype == 0 ? 1 : ctype == 2 ? 3 : ctype == 3 ? 1 : ctype == 4 ? 2 : ctype == 6 ? 4 : 0;
    b32 okdepth = depth == 8 || depth == 16 || (ctype == 3 && (depth == 1 || depth == 2 || depth == 4)) || (ctype == 0 && depth < 8 && depth > 0 && (depth & (depth - 1)) == 0);
    if (!seen_ihdr || !ch || !okdepth || interlace || w != w0 || h != h0 || zlen < 2) {
        br_reset(a, mk);
        return 0;
    }
    iz bpp = ((iz)ch * depth + 7) / 8, stride = ((iz)w * ch * depth + 7) / 8;
    iz rawlen = (stride + 1) * (iz)h;
    uint8_t *raw = (uint8_t *)br_alloc(a, rawlen, 16);
    if (!raw) { br_reset(a, mk); return 0; }
    br__inf s;
    memset(&s, 0, sizeof s);
    s.in = z + 2;   // the zlib header (its check bits are not needed)
    s.inlen = zlen - 2;
    s.out = raw;
    s.outlen = rawlen;
    if ((z[0] & 15) != 8 || !br__inflate(&s) || s.outpos != rawlen) { br_reset(a, mk); return 0; }
    // unfilter in place
    for (uint32_t y = 0; y < h; y++) {
        uint8_t *row = raw + (iz)y * (stride + 1), *cur = row + 1, *prev = y ? row - stride : 0;
        int ft = row[0];
        for (iz i = 0; i < stride; i++) {
            int aa = i >= bpp ? cur[i - bpp] : 0, b = prev ? prev[i] : 0, c = (prev && i >= bpp) ? prev[i - bpp] : 0;
            int v;
            switch (ft) {
            case 0: v = 0; break;
            case 1: v = aa; break;
            case 2: v = b; break;
            case 3: v = (aa + b) / 2; break;
            case 4: {
                int pp = aa + b - c, pa = pp > aa ? pp - aa : aa - pp, pb = pp > b ? pp - b : b - pp, pc = pp > c ? pp - c : c - pp;
                v = (pa <= pb && pa <= pc) ? aa : pb <= pc ? b : c;
                break;
            }
            default: br_reset(a, mk); return 0;
            }
            cur[i] = (uint8_t)(cur[i] + v);
        }
    }
    for (uint32_t y = 0; y < h; y++) {
        uint8_t const *row = raw + (iz)y * (stride + 1) + 1;
        for (uint32_t x = 0; x < w; x++) {
            uint8_t *o = rgba + ((iz)y * w + x) * 4;
            uint16_t sv[4] = {0, 0, 0, 0};
            if (depth < 8) {
                int per = 8 / depth, sh = (int)(8 - depth * (int)(x % (uint32_t)per + 1));
                int v = (row[x / (uint32_t)per] >> sh) & ((1 << depth) - 1);
                if (ctype == 3) { memcpy(o, pal[v], 4); continue; }
                sv[0] = (uint16_t)(v * 255 / ((1 << depth) - 1));
                o[0] = o[1] = o[2] = (uint8_t)sv[0];
                o[3] = haskey && v == key[0] ? 0 : 255;
                continue;
            }
            for (int k = 0; k < ch; k++)
                sv[k] = depth == 16 ? (uint16_t)(row[(x * (uint32_t)ch + (uint32_t)k) * 2] << 8 | row[(x * (uint32_t)ch + (uint32_t)k) * 2 + 1])
                                    : row[x * (uint32_t)ch + (uint32_t)k];
            int sh = depth == 16 ? 8 : 0;
            switch (ctype) {
            case 0: o[0] = o[1] = o[2] = (uint8_t)(sv[0] >> sh); o[3] = haskey && sv[0] == key[0] ? 0 : 255; break;
            case 2: for (int k = 0; k < 3; k++) o[k] = (uint8_t)(sv[k] >> sh);
                    o[3] = haskey && sv[0] == key[0] && sv[1] == key[1] && sv[2] == key[2] ? 0 : 255; break;
            case 3: memcpy(o, pal[sv[0] & 255], 4); break;
            case 4: o[0] = o[1] = o[2] = (uint8_t)(sv[0] >> sh); o[3] = (uint8_t)(sv[1] >> sh); break;
            default: for (int k = 0; k < 4; k++) o[k] = (uint8_t)(sv[k] >> sh); break;
            }
        }
    }
    br_reset(a, work);
    out->rgba = rgba;
    out->width = (int32_t)w;
    out->height = (int32_t)h;
    out->srgb = 1;
    return 1;
}

static int32_t br__hostfetch(void *ctx, br_str uri, br_arena *a, br_str *out)
{
    char path[4096];
    char const *dir = (char const *)ctx;
    iz dl = (iz)strlen(dir);
    // files beside the model only: no absolute paths, no way up
    if (uri.len <= 0 || uri.len + dl + 2 > (iz)sizeof path || uri.data[0] == '/') return 0;
    for (iz i = 0; i + 1 < uri.len; i++) if (uri.data[i] == '.' && uri.data[i + 1] == '.') return 0;
    for (iz i = 0; i < uri.len; i++) if (uri.data[i] == '%' || uri.data[i] == ':' || uri.data[i] == '\\') return 0;
    memcpy(path, dir, (size_t)dl);
    path[dl] = '/';
    memcpy(path + dl + 1, uri.data, (size_t)uri.len);
    path[dl + 1 + uri.len] = 0;
    *out = br_readfile(a, path);
    return out->data != 0;
}

static int32_t br__hostdecode(void *ctx, br_str bytes, br_arena *a, br_texdata *out)
{
    (void)ctx;
    return br_png_decode(a, bytes, out);
}

br_gltfio br_hostgltf(char const *dir)
{
    br_gltfio io;
    io.ctx = (void *)(dir ? dir : ".");
    io.fetch = br__hostfetch;
    io.decode = br__hostdecode;
    return io;
}
// ---- A whole program: br_start, br_frame, br_snap, br_end --------------

#ifdef BRAYER_SDL
#include <SDL3/SDL.h>
#endif

static struct {
    br_engine *e;
    br_arena   arena;
    double     t0;
#ifdef BRAYER_SDL
    SDL_Window   *win;
    SDL_GLContext gl;
#endif
} br__app;

static void br__app_close(void);

static void br__app_diag(void *ctx, br_diag const *d)
{
    (void)ctx;
    fprintf(stderr, "brayer: %.*s\n", (int)d->msg.len, d->msg.data);
}

#ifdef BRAYER_SDL
static br_glfn br__sdlproc(void *ctx, char const *name)
{
    (void)ctx;
    return (br_glfn)SDL_GL_GetProcAddress(name);
}
#endif

br_engine *br_start(char const *title, int32_t w, int32_t h)
{
    if (br__app.e) {
        fprintf(stderr, "br_start: one at a time (br_end the last one first)\n");
        return 0;
    }
    if (w <= 0 || h <= 0) {
        fprintf(stderr, "br_start: the size must be positive\n");
        return 0;
    }
    br_host host;
    memset(&host, 0, sizeof host);
    host.diag = br__app_diag;
    int32_t pw = w, ph = h;
    if (title) {
#ifdef BRAYER_SDL
        if (!SDL_Init(SDL_INIT_VIDEO)) {
            fprintf(stderr, "br_start: SDL: %s\n", SDL_GetError());
            return 0;
        }
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 5);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        br__app.win = SDL_CreateWindow(title, w, h, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
        br__app.gl = br__app.win ? SDL_GL_CreateContext(br__app.win) : 0;
        if (!br__app.gl) {
            fprintf(stderr, "br_start: no OpenGL 4.5 window: %s\n", SDL_GetError());
            if (br__app.win) SDL_DestroyWindow(br__app.win);
            br__app.win = 0;
            SDL_Quit();
            return 0;
        }
        SDL_GL_SetSwapInterval(1);
        SDL_GetWindowSizeInPixels(br__app.win, &pw, &ph);
        host.glproc = br__sdlproc;
#else
        fprintf(stderr, "br_start: a window needs BRAYER_SDL defined where brayer's implementation is compiled (and SDL3 linked); title 0 draws without one\n");
        return 0;
#endif
    } else {
        host.glproc = br_hostgl();
        if (!host.glproc) {
            fprintf(stderr, "br_start: no headless OpenGL 4.5 (EGL)\n");
            return 0;
        }
    }
    br__app.arena = br_newarena(16 << 20);
    br_engine *e = br_new(&br__app.arena, 0, &host);
    br_viewdesc vd;
    memset(&vd, 0, sizeof vd);
    vd.width = pw;
    vd.height = ph;
    vd.features = BR_RICH;
    vd.to_framebuffer = title != 0;
    br_view v = br_view_make(e, &vd);
    if (!e || !v.id) {
        fprintf(stderr, "br_start: no engine or view\n");
        br__app.e = e;
        br__app_close();
        return 0;
    }
    br_camera c;
    memset(&c, 0, sizeof c);
    c.position = br__v3(0, 2, 6);
    c.target = br__v3(0, 0.5f, 0);
    br_view_set_camera(e, v, &c, 0);
    br__app.e = e;
    br__app.t0 = br_hostclock(0);
    br_update(e, 0);
    return e;
}

int32_t br_frame(br_engine *e)
{
    if (!e || e != br__app.e) return 0;
#ifdef BRAYER_SDL
    if (!br__app.win) return 0;
    br_view v = br_main_view(e);
    double now = br_hostclock(0) - br__app.t0, wake = br_wake(e);
    SDL_Event ev;
    b32 have;
    if (wake > now) {
        double ms = (wake - now) * 1000 + 1;
        have = SDL_WaitEventTimeout(&ev, wake > 1e300 || ms > 1e9 ? -1 : (Sint32)ms);
    } else {
        have = SDL_PollEvent(&ev);
    }
    for (; have; have = SDL_PollEvent(&ev)) {
        if (ev.type == SDL_EVENT_QUIT) return 0;
        if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.key == SDLK_ESCAPE) return 0;
        if (ev.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
            br__view *vp = br__viewp(e, v);
            if (vp) {
                br_viewdesc d = vp->d;
                d.width = ev.window.data1;
                d.height = ev.window.data2;
                br_view_set(e, v, &d);
            }
        }
        if (ev.type == SDL_EVENT_MOUSE_MOTION && (ev.motion.state & SDL_BUTTON_LMASK) && v.id) {
            br_camera c = br_orbit(br_view_get_camera(e, v), ev.motion.xrel * 0.008f, ev.motion.yrel * 0.008f, 1);
            br_view_set_camera(e, v, &c, 0);
        }
        if (ev.type == SDL_EVENT_MOUSE_WHEEL && v.id) {
            br_camera c = br_orbit(br_view_get_camera(e, v), 0, 0, powf(0.9f, ev.wheel.y));
            br_view_set_camera(e, v, &c, 0);
        }
    }
    br_update(e, br_hostclock(0) - br__app.t0);
    if (br_draw(e, v)) SDL_GL_SwapWindow(br__app.win);
    return 1;
#else
    return 0;
#endif
}

int32_t br_snap(br_engine *e, char const *path, double time)
{
    if (!e || e != br__app.e) return 0;
#ifdef BRAYER_SDL
    if (br__app.win) {
        fprintf(stderr, "br_snap: for br_start without a window\n");
        return 0;
    }
#endif
    br_view v = br_main_view(e);
    br__view *vp = br__viewp(e, v);
    if (!vp) return 0;
    // the same time again changes nothing, so the view refines until done
    for (int32_t i = 0; i < 256; i++) {
        br_update(e, time);
        if (!br_draw(e, v) && i > 0) break;
    }
    int32_t w = vp->d.width, h = vp->d.height;
    uint8_t *rgba = (uint8_t *)malloc((size_t)w * (size_t)h * 4);
    int32_t ok = rgba && br_view_read(e, v, rgba) && br_writepng(path, w, h, rgba);
    if (!ok) fprintf(stderr, "br_snap: could not write %s\n", path);
    free(rgba);
    return ok;
}

static void br__app_close(void)
{
    if (br__app.e) br_free(br__app.e);
    br_freechain(&br__app.arena);
#ifdef BRAYER_SDL
    if (br__app.win) {
        SDL_GL_DestroyContext(br__app.gl);
        SDL_DestroyWindow(br__app.win);
        SDL_Quit();
    }
#endif
    memset(&br__app, 0, sizeof br__app);
}

void br_end(br_engine *e)
{
    if (e && e == br__app.e) br__app_close();
}
#endif   // BRAYER_HOSTED

#undef br__i8
#undef br__u8
#undef br__i16
#undef br__u16
#undef br__i32
#undef br__u32
#undef br__i64
#undef br__u64
#endif   // BRAYER_IMPLEMENTED
#endif   // BRAYER_IMPLEMENTATION
