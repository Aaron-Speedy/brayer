// Ambient occlusion at half size from the prepass depth: positions
// rebuilt from depth, the normal from the flatter neighbours, a hemisphere
// of samples (rotated per pixel and per refinement frame); each sample
// occludes by how far it is buried, ramped (not a step), and only within
// range. Output: (occlusion, view depth) for the blur.
in vec2 v_uv;
layout(location = 0) out vec4 o_color;
layout(binding = 4) uniform sampler2D br_depth;
uniform float u_radius;
uniform vec2 u_src_px;   // 1 / the depth texture's size
uniform int u_samples;   // NS: a uniform, so compilers keep the loop (unrolled, it compiled 2x slower)

// Depth, filtered: planes stay planes. (GLSL ES 3.00: depth textures are
// not filterable, so the four texels are read and mixed here.)
float br_depth_at(vec2 uv)
{
#ifdef BR_ES
    vec2 sz = vec2(textureSize(br_depth, 0)), t = uv * sz - 0.5, f = fract(t);
    ivec2 i = ivec2(floor(t)), hi = ivec2(sz) - 1;
    float a = texelFetch(br_depth, clamp(i, ivec2(0), hi), 0).r;
    float b = texelFetch(br_depth, clamp(i + ivec2(1, 0), ivec2(0), hi), 0).r;
    float c = texelFetch(br_depth, clamp(i + ivec2(0, 1), ivec2(0), hi), 0).r;
    float d = texelFetch(br_depth, clamp(i + ivec2(1, 1), ivec2(0), hi), 0).r;
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
#else
    return textureLod(br_depth, uv, 0.0).r;
#endif
}

// View-space position from depth with the projection's own terms (no
// matrix products): perspective zv = -P14 / (d + P10), x and y back
// through the jittered projection; orthographic zv = (d - P14) / P10.
vec3 br_vpos(vec2 uv)
{
    float d = br_depth_at(uv);
    vec2 ndc = uv * 2.0 - 1.0;
    if (u_proj[3][3] == 0.0) {
        float zv = -u_proj[3][2] / (d + u_proj[2][2]);
        return vec3(-zv * (ndc.x + u_proj[2][0]) / u_proj[0][0], -zv * (ndc.y + u_proj[2][1]) / u_proj[1][1], zv);
    }
    float zv = (d - u_proj[3][2]) / u_proj[2][2];
    return vec3((ndc.x - u_proj[3][0]) / u_proj[0][0], (ndc.y - u_proj[3][1]) / u_proj[1][1], zv);
}

void main()
{
    vec2 uv = v_uv;
    float z0 = br_depth_at(uv);
    // nothing there: far (65504 is the largest half float; 1e6 would be
    // infinity on some GPUs, and the blur would make NaN of it)
    if (z0 <= 0.0) { o_color = vec4(1.0, 6e4, 0.0, 1.0); return; }
    vec3 P = br_vpos(uv);
    vec3 pr = br_vpos(uv + vec2(u_src_px.x, 0.0)) - P, pl = P - br_vpos(uv - vec2(u_src_px.x, 0.0));
    vec3 pu = br_vpos(uv + vec2(0.0, u_src_px.y)) - P, pd = P - br_vpos(uv - vec2(0.0, u_src_px.y));
    vec3 dx = abs(pr.z) < abs(pl.z) ? pr : pl, dy = abs(pu.z) < abs(pd.z) ? pu : pd;
    vec3 N = normalize(cross(dx, dy));
    if (dot(N, P) > 0.0) N = -N;
    float ang = br_noise(gl_FragCoord.xy) * 6.2831853;
    vec3 T = normalize(cross(N, abs(N.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0)));
    vec3 B = cross(N, T);
    vec3 T2 = T * cos(ang) + B * sin(ang), B2 = cross(N, T2);
    float radius = u_radius;
    float occ = 0.0;
    const int NS = 8;
    for (int i = 0; i < u_samples; i++) {
        float f = (float(i) + 0.5) / float(NS);
        float a = float(i) * 2.39996323;
        float up = sqrt(f), side = sqrt(1.0 - f);
        vec3 dir = T2 * (cos(a) * side) + B2 * (sin(a) * side) + N * up;
        vec3 S = P + dir * radius * mix(0.15, 1.0, f * f);
        vec4 c = u_proj * vec4(S, 1.0);
        vec2 su = c.xy / c.w * 0.5 + 0.5;
        if (any(lessThan(su, vec2(0.0))) || any(greaterThan(su, vec2(1.0)))) continue;
        vec3 Q = br_vpos(su);
        float buried = Q.z - S.z;
        float range = smoothstep(0.0, 1.0, radius / max(abs(P.z - Q.z), 1e-4));
        float bias = 0.03 * radius + 0.002 * -P.z;
        occ += smoothstep(bias, bias + 0.2 * radius, buried) * range;
    }
    o_color = vec4(pow(clamp(1.0 - occ / float(NS), 0.0, 1.0), 1.5), -P.z, 0.0, 1.0);
}
