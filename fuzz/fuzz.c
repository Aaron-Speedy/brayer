// Fuzz target for every parser: glTF (JSON and GLB, with accessors,
// buffers, data URIs, nodes and animations), and PNG (with inflate).
// The first input byte picks the target and the arena size, so the
// fuzzer also explores running out of memory at every point (allocation
// failure injection: the arena is fixed and small).
//
//   clang -g -O1 -fsanitize=fuzzer,address,undefined fuzz/fuzz.c -lm
// or, without libFuzzer, build with -DSTANDALONE and pass files.
#define BRAYER_IMPLEMENTATION
#define BRAYER_HOSTED
#include "../brayer.h"
#include <stdio.h>
#include <stdlib.h>

static int32_t fz_fetch(void *ctx, br_str uri, br_arena *a, br_str *out) { (void)ctx; (void)uri; (void)a; (void)out; return 0; }
static int32_t fz_decode(void *ctx, br_str bytes, br_arena *a, br_texdata *out) { (void)ctx; return br_png_decode(a, bytes, out); }

int LLVMFuzzerTestOneInput(uint8_t const *data, size_t size)
{
    if (size < 1) return 0;
    uint8_t sel = data[0];
    br_str in = {(char const *)data + 1, (ptrdiff_t)size - 1};
    // engine and scratch: fixed blocks, sizes from the selector byte
    static char *mem;
    if (!mem) mem = malloc(64 << 20);
    ptrdiff_t esize = (ptrdiff_t)(1 << 20) << (sel & 3);           // 1..8 MiB
    ptrdiff_t ssize = (ptrdiff_t)(4096) << ((sel >> 2) & 15);       // 4 KiB..128 MiB, capped
    if (ssize > (48 << 20)) ssize = 48 << 20;
    br_arena ea = {mem, mem + esize, 0, 0, 0, 0};
    br_arena sa = {mem + esize, mem + esize + ssize, 0, 0, 0, 0};
    if (sel & 0x80) {
        br_texdata t;
        br_png_decode(&sa, in, &t);
        return 0;
    }
    br_host h = {0};
    br_engine *e = br_new(&ea, &(br_desc){.max_nodes = 2048, .max_meshes = 256, .max_materials = 256, .max_textures = 8,
                                          .vertex_bytes = 1 << 20, .index_bytes = 1 << 20, .max_keys = 4096}, &h);
    if (!e) return 0;
    br_gltfio io = {0, fz_fetch, fz_decode};
    br_gltf g;
    br_gltf_load(e, &sa, in, &io, &g);
    for (int32_t i = 0; i < g.nanims && g.anims; i++) br_anim_play(e, g.anims[i], 0, 1, 1);
    br_update(e, 0.5);
    br_update(e, 1.5);
    // rays through the middle of what was loaded, from above and in front
    // (they build and walk the picking BVHs)
    br_hit hit;
    br_v3 c = {(g.lo.x + g.hi.x) * 0.5f, (g.lo.y + g.hi.y) * 0.5f, (g.lo.z + g.hi.z) * 0.5f};
    br_raycast(e, (br_v3){c.x + 0.01f, g.hi.y + 1, c.z + 0.02f}, (br_v3){0, -1, 0}, 0, &hit);
    br_raycast(e, (br_v3){c.x + 0.03f, c.y + 0.01f, g.hi.z + 1}, (br_v3){0, 0, -1}, 0, &hit);
    br_gltf_drop(e, &g);
    br_update(e, 2.5);
    return 0;
}

#ifdef STANDALONE
int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        FILE *f = fopen(argv[i], "rb");
        if (!f) continue;
        static uint8_t buf[1 << 26];
        size_t n = fread(buf, 1, sizeof buf, f);
        fclose(f);
        LLVMFuzzerTestOneInput(buf, n);
    }
    return 0;
}
#endif
