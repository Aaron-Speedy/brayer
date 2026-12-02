// The occlusion blurred over 4x4, weighted by depth along the surface's
// own slope, so it stays on its surface and the per-pixel rotation's
// pattern is averaged away.
in vec2 v_uv;
layout(location = 0) out vec4 o_color;
layout(binding = 4) uniform sampler2D br_src;

void main()
{
    ivec2 t = ivec2(gl_FragCoord.xy), hs = textureSize(br_src, 0) - 1;
    float zc = texelFetch(br_src, t, 0).g;
    float r = texelFetch(br_src, min(t + ivec2(1, 0), hs), 0).g - zc, l = zc - texelFetch(br_src, max(t - ivec2(1, 0), 0), 0).g;
    float u = texelFetch(br_src, min(t + ivec2(0, 1), hs), 0).g - zc, d = zc - texelFetch(br_src, max(t - ivec2(0, 1), 0), 0).g;
    vec2 g = vec2(abs(r) < abs(l) ? r : l, abs(u) < abs(d) ? u : d);
    float s = 0.0, w = 0.0;
    for (int y = -2; y < 2; y++)
        for (int x = -2; x < 2; x++) {
            ivec2 q = clamp(t + ivec2(x, y), ivec2(0), hs);
            vec2 v = texelFetch(br_src, q, 0).rg;
            float k = max(0.0, 1.0 - abs(v.y - zc - dot(g, vec2(q - t))) / (0.03 * zc + 0.003)) + (x == 0 && y == 0 ? 1e-3 : 0.0);
            s += v.x * k;
            w += k;
        }
    o_color = vec4(s / w, zc, 0.0, 1.0);
}
