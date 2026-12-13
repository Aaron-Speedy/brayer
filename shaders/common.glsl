// Shared by every brayer shader: the frame's values, the scene's buffers,
// color, BRDF and sky functions.

layout(std140, binding = 0) uniform BrFrame {
    mat4 u_vp, u_view, u_proj, u_ivp;
    mat4 u_shadow[4];
    vec4 u_eye;          // xyz, time
    vec4 u_sun_dir;      // toward the sun, w: 1 if there is a sun
    vec4 u_sun_color;    // rgb * intensity, w: shadows (1) or not
    vec4 u_viewport;     // w, h, 1/w, 1/h
    vec4 u_cluster;      // nx, ny, nz, z slice scale
    vec4 u_cluster2;     // near, tile width px, tile height px, z slice bias
    vec4 u_splits;       // cascade far ends, view depth
    vec4 u_shadowp;      // 1/size, cascades, normal bias, 1/spot atlas size
    vec4 u_texel;        // world size of a shadow texel per cascade
    vec4 u_env;          // specular mips, -, exposure, ao strength
    vec4 u_fog;          // density, height, falloff, on
    vec4 u_fog_color;
    vec4 u_sh[9];
    vec4 u_sky_zen, u_sky_hor, u_sky_gnd;
    vec4 u_misc;         // tonemap, direct out, refine index, ao on
    vec4 u_jitter;       // noise offset (refinement), -, -, -
    vec4 u_grid;         // step, -, -, -
    vec4 u_grid_color;
    vec4 u_outline[3];
    vec4 u_outline_p;    // width px, -, -, -
    vec4 u_fwd;          // camera forward, -
    vec4 u_bloom;        // strength, -, -, -
    vec4 u_grade;        // saturation, contrast, vignette, any grading (0 or 1)
    vec4 u_gain;         // white balance multipliers
    vec4 u_es;           // GLES3 profile: texel offsets of the light indices, lights, materials, node slots
};

struct BrInst { vec4 r0, r1, r2; uvec4 m; };            // m: mat, flags, tint
struct BrMat {
    vec4 color, emissive, pbr, misc;
    uvec4 tex, tex2;
    vec4 params[2];
};
struct BrLight { vec4 pos, color, dir, spot, shadow; };   // shadow: first tile, -, -, on
#ifdef BR_ES
// GLSL ES 3.00 (WebGL 2) has no storage buffers: the same records are
// texels of two unsigned integer textures, 2048 texels a row. br_scene:
// the instances (4 texels each), then the materials (8, from u_es.z);
// br_framedata, written every frame: the clusters (two to a texel), the
// lights (5 texels each, from u_es.y), the light indices (four to a
// texel, from u_es.x). The shadow matrices are a uniform block.
layout(binding = 16) uniform highp usampler2D br_scene;
layout(binding = 17) uniform highp usampler2D br_framedata;
layout(std140, binding = 1) uniform BrShadowMats { mat4 br_shadowmats[16]; };   // per atlas tile
uvec4 br_texel(highp usampler2D s, int i) { return texelFetch(s, ivec2(i & 2047, i >> 11), 0); }
BrInst br_inst_at(uint i)
{
    int b = int(i) * 4;
    BrInst r;
    r.r0 = uintBitsToFloat(br_texel(br_scene, b));
    r.r1 = uintBitsToFloat(br_texel(br_scene, b + 1));
    r.r2 = uintBitsToFloat(br_texel(br_scene, b + 2));
    r.m = br_texel(br_scene, b + 3);
    return r;
}
BrMat br_mat_at(uint i)
{
    int b = int(u_es.z) + int(i) * 8;
    BrMat r;
    r.color = uintBitsToFloat(br_texel(br_scene, b));
    r.emissive = uintBitsToFloat(br_texel(br_scene, b + 1));
    r.pbr = uintBitsToFloat(br_texel(br_scene, b + 2));
    r.misc = uintBitsToFloat(br_texel(br_scene, b + 3));
    r.tex = br_texel(br_scene, b + 4);
    r.tex2 = br_texel(br_scene, b + 5);
    r.params[0] = uintBitsToFloat(br_texel(br_scene, b + 6));
    r.params[1] = uintBitsToFloat(br_texel(br_scene, b + 7));
    return r;
}
BrLight br_light_at(uint i)
{
    int b = int(u_es.y) + int(i) * 5;
    BrLight r;
    r.pos = uintBitsToFloat(br_texel(br_framedata, b));
    r.color = uintBitsToFloat(br_texel(br_framedata, b + 1));
    r.dir = uintBitsToFloat(br_texel(br_framedata, b + 2));
    r.spot = uintBitsToFloat(br_texel(br_framedata, b + 3));
    r.shadow = uintBitsToFloat(br_texel(br_framedata, b + 4));
    return r;
}
uvec2 br_cluster_at(int i)
{
    uvec4 t = br_texel(br_framedata, i >> 1);
    return (i & 1) == 0 ? t.xy : t.zw;
}
// the node slot of a draw's instance: the draw's root (its first slot)
// plus the instance, four slots a texel
uniform int u_root;
uint br_slot_at(int k)
{
    uvec4 t = br_texel(br_framedata, int(u_es.w) + (k >> 2));
    int c = k & 3;
    return c == 0 ? t.x : c == 1 ? t.y : c == 2 ? t.z : t.w;
}
// a draw's root: u_root, or with multi-draw (WEBGL_multi_draw: the
// vertex shaders of BR_MULTIDRAW) entry gl_DrawID of the batch's table of
// roots, which follows the slots (u_root is where the batch's entries begin)
#ifdef BR_MULTIDRAW
#define BR_ROOT int(br_slot_at(u_root + gl_DrawID))
#else
#define BR_ROOT u_root
#endif
uint br_lidx_at(uint i)
{
    uvec4 t = br_texel(br_framedata, int(u_es.x) + int(i >> 2u));
    uint k = i & 3u;
    return k == 0u ? t.x : k == 1u ? t.y : k == 2u ? t.z : t.w;
}
#else
layout(std430, binding = 1) readonly buffer BrInsts { BrInst br_inst[]; };
layout(std430, binding = 2) readonly buffer BrMats { BrMat br_mats[]; };
layout(std430, binding = 3) readonly buffer BrLights { BrLight br_lights[]; };
layout(std430, binding = 4) readonly buffer BrClusters { uvec2 br_clusters[]; };
layout(std430, binding = 5) readonly buffer BrLidx { uint br_lidx[]; };
layout(std430, binding = 8) readonly buffer BrShadowMats { mat4 br_shadowmats[]; };   // per atlas tile
#define br_inst_at(i) br_inst[i]
#define br_mat_at(i) br_mats[i]
#define br_light_at(i) br_lights[i]
#define br_cluster_at(i) br_clusters[i]
#define br_lidx_at(i) br_lidx[i]
#endif

const float BR_PI = 3.14159265358979;

float br_time() { return u_eye.w; }

vec3 br_srgb_to_linear(vec3 c)
{
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

vec3 br_linear_to_srgb(vec3 c)
{
    c = max(c, vec3(0.0));
    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));
}

// Khronos PBR Neutral: colors up to about 0.8 come out as they went in,
// so a chosen paint color is the color shown; highlights roll off.
vec3 br_tone_neutral(vec3 c)
{
    float x = min(c.r, min(c.g, c.b));
    float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;
    c -= offset;
    float peak = max(c.r, max(c.g, c.b));
    const float start = 0.8 - 0.04, desat = 0.15;
    if (peak < start) return c;
    const float d = 1.0 - start;
    float np = 1.0 - d * d / (peak + d - start);
    c *= np / peak;
    float g = 1.0 - 1.0 / (desat * (peak - np) + 1.0);
    return mix(c, vec3(np), g);
}

vec3 br_tone_aces(vec3 x)   // Narkowicz's fit
{
    x *= 0.6;
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

vec3 br_tonemap(vec3 c)
{
    c *= u_env.z;
    int t = int(u_misc.x);
    if (t == 1) return br_tone_aces(c);
    if (t == 2) return clamp(c, 0.0, 1.0);
    return br_tone_neutral(c);
}

// Interleaved gradient noise (Jimenez), offset per refinement frame.
float br_noise(vec2 p)
{
    p += u_jitter.xy * 5.588238;
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

// The procedural sky, as br__sky on the CPU, plus the sun's glow.
vec3 br_sky_radiance(vec3 d, bool disk)
{
    vec3 c;
    if (d.y >= 0.0) c = mix(u_sky_hor.rgb, u_sky_zen.rgb, sqrt(min(d.y, 1.0)));
    else c = mix(u_sky_hor.rgb, u_sky_gnd.rgb, 1.0 - exp(d.y * 5.0));
    if (disk && u_sun_dir.w > 0.0) {
        float s = max(dot(d, u_sun_dir.xyz), 0.0);
        c += u_sun_color.rgb * (pow(s, 600.0) * 0.6 + pow(s, 24.0) * 0.04);
        c += u_sun_color.rgb * smoothstep(0.99995, 0.99999, s) * 40.0;
    }
    return c;
}

vec3 br_sh(vec3 n)
{
    return max(u_sh[0].rgb * 0.282095
             + u_sh[1].rgb * 0.488603 * n.y + u_sh[2].rgb * 0.488603 * n.z + u_sh[3].rgb * 0.488603 * n.x
             + u_sh[4].rgb * 1.092548 * n.x * n.y + u_sh[5].rgb * 1.092548 * n.y * n.z
             + u_sh[6].rgb * 0.315392 * (3.0 * n.z * n.z - 1.0)
             + u_sh[7].rgb * 1.092548 * n.x * n.z + u_sh[8].rgb * 0.546274 * (n.x * n.x - n.y * n.y), vec3(0.0));
}

// Filament's standard model.
float br_D_GGX(float NoH, float a)
{
    float a2 = a * a, f = (NoH * a2 - NoH) * NoH + 1.0;
    return a2 / (BR_PI * f * f);
}

float br_V_SmithGGXCorrelated(float NoV, float NoL, float a)
{
    float a2 = a * a;
    float gv = NoL * sqrt(NoV * NoV * (1.0 - a2) + a2);
    float gl = NoV * sqrt(NoL * NoL * (1.0 - a2) + a2);
    return 0.5 / (gv + gl);
}

vec3 br_F_Schlick(vec3 f0, float VoH)
{
    float f = pow(1.0 - VoH, 5.0);
    return f + f0 * (1.0 - f);
}

vec4 br_unpack(uint c)
{
    return vec4(float(c & 255u), float((c >> 8) & 255u), float((c >> 16) & 255u), float(c >> 24)) / 255.0;
}
