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
};

struct BrInst { vec4 r0, r1, r2; uvec4 m; };            // m: mat, flags, tint
struct BrMat {
    vec4 color, emissive, pbr, misc;
    uvec4 tex, tex2;
    vec4 params[2];
};
struct BrLight { vec4 pos, color, dir, spot, shadow; };   // shadow: first tile, -, -, on
layout(std430, binding = 1) readonly buffer BrInsts { BrInst br_inst[]; };
layout(std430, binding = 2) readonly buffer BrMats { BrMat br_mats[]; };
layout(std430, binding = 3) readonly buffer BrLights { BrLight br_lights[]; };
layout(std430, binding = 4) readonly buffer BrClusters { uvec2 br_clusters[]; };
layout(std430, binding = 5) readonly buffer BrLidx { uint br_lidx[]; };
layout(std430, binding = 8) readonly buffer BrShadowMats { mat4 br_shadowmats[]; };   // per atlas tile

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

vec3 br_tone_agx(vec3 c)    // AgX base, Wrensch's polynomial fit
{
    const mat3 inm = mat3(0.842479062253094, 0.0423282422610123, 0.0423756549057051,
                          0.0784335999999992, 0.878468636469772, 0.0784336,
                          0.0792237451477643, 0.0791661274605434, 0.879142973793104);
    const mat3 outm = mat3(1.19687900512017, -0.0528968517574562, -0.0529716355144438,
                           -0.0980208811401368, 1.15190312990417, -0.0980434501171241,
                           -0.0990297440797205, -0.0989611768448433, 1.15107367264116);
    c = inm * max(c, vec3(1e-10));
    c = clamp(log2(c), -12.47393, 4.026069);
    c = (c + 12.47393) / 16.49999;
    vec3 x2 = c * c, x4 = x2 * x2;
    c = 15.5 * x4 * x2 - 40.14 * x4 * c + 31.96 * x4 - 6.868 * x2 * c + 0.4298 * x2 + 0.1191 * c - 0.00232;
    c = outm * c;
    return br_srgb_to_linear(clamp(c, 0.0, 1.0));
}

vec3 br_tonemap(vec3 c)
{
    c *= u_env.z;
    int t = int(u_misc.x);
    if (t == 1) return br_tone_aces(c);
    if (t == 2) return br_tone_agx(c);
    if (t == 3) return clamp(c, 0.0, 1.0);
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
    else c = mix(u_sky_hor.rgb, u_sky_gnd.rgb, 1.0 - exp(d.y * 12.0));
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
