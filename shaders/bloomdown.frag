// Bloom, down: a 13-tap filter (Jimenez, Call of Duty), the first level
// weighting each group by 1/(1 + luma) so single bright pixels do not
// flicker.
in vec2 v_uv;
layout(location = 0) out vec4 o_color;
layout(binding = 4) uniform sampler2D br_src;
uniform int u_first;
uniform vec2 u_src_px;   // 1 / the source's size
#ifndef BR_ES
layout(binding = 7) uniform sampler2DMS br_ms;
#endif
uniform int u_ms;        // first level from the multisampled picture

vec3 br_t(vec2 o) { return textureLod(br_src, v_uv + o * u_src_px, 0.0).rgb; }
float br_k(vec3 c) { return 1.0; }

// The first level, a quarter of the picture's size: four taps, each the
// middle of a 2x2 block of a 4x4 (bilinear on a plain picture, sample 0
// of a multisampled one), each weighted by 1/(1 + luma) (Karis) so a lone
// bright pixel cannot flicker.
vec3 br_first()
{
    vec3 s = vec3(0.0);
    float w = 0.0;
    for (int i = 0; i < 4; i++) {
        vec2 o = vec2((i & 1) == 0 ? -1.0 : 1.0, (i & 2) == 0 ? -1.0 : 1.0);
        vec3 c;
#ifndef BR_ES
        if (u_ms != 0) c = texelFetch(br_ms, ivec2(v_uv / u_src_px + o), 0).rgb;
        else
#endif
        c = textureLod(br_src, v_uv + o * u_src_px, 0.0).rgb;
        float k = 1.0 / (1.0 + dot(c, vec3(0.2126, 0.7152, 0.0722)));
        s += c * k;
        w += k;
    }
    return s / w;
}

void main()
{
    if (u_first != 0) { o_color = vec4(br_first(), 1.0); return; }
    vec3 a = br_t(vec2(-2, 2)), b = br_t(vec2(0, 2)), c = br_t(vec2(2, 2));
    vec3 d = br_t(vec2(-2, 0)), e = br_t(vec2(0, 0)), f = br_t(vec2(2, 0));
    vec3 g = br_t(vec2(-2, -2)), h = br_t(vec2(0, -2)), i = br_t(vec2(2, -2));
    vec3 j = br_t(vec2(-1, 1)), k = br_t(vec2(1, 1)), l = br_t(vec2(-1, -1)), m = br_t(vec2(1, -1));
    vec3 g0 = (j + k + l + m) * 0.25, g1 = (a + b + d + e) * 0.25, g2 = (b + c + e + f) * 0.25;
    vec3 g3 = (d + e + g + h) * 0.25, g4 = (e + f + h + i) * 0.25;
    float w0 = br_k(g0) * 0.5, w1 = br_k(g1) * 0.125, w2 = br_k(g2) * 0.125, w3 = br_k(g3) * 0.125, w4 = br_k(g4) * 0.125;
    vec3 s = (g0 * w0 + g1 * w1 + g2 * w2 + g3 * w3 + g4 * w4) / (w0 + w1 + w2 + w3 + w4);
    o_color = vec4(s, 1.0);
}
