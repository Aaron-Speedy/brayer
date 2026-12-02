// The HDR picture to display colors: bloom mixed in, tone mapped,
// outlines drawn round outlined nodes; written linear (the target
// accumulates refinement frames, or is the sRGB output).
in vec2 v_uv;
layout(location = 0) out vec4 o_color;
layout(binding = 4) uniform sampler2D br_hdr;
layout(binding = 5) uniform sampler2D br_bloomtex;
layout(binding = 6) uniform sampler2D br_mask;
uniform int u_has_bloom;
uniform int u_has_outline;

void main()
{
    vec4 h = textureLod(br_hdr, v_uv, 0.0);
    vec3 c = h.rgb;
    if (u_has_bloom != 0) c = mix(c, textureLod(br_bloomtex, v_uv, 0.0).rgb * u_bloom.y, u_bloom.x);
    // alpha: how much of the pixel is lit (tone mapped) rather than a
    // display color (unlit things, lines, the background), shown as given
    c = mix(h.rgb, br_tonemap(c), clamp(h.a, 0.0, 1.0));
    if (u_has_outline != 0) {
        vec2 px = u_viewport.zw;
        float m0 = textureLod(br_mask, v_uv, 0.0).r;
        float w = u_outline_p.x;
        // the strongest group near this pixel that differs from it
        float best = 0.0, cov = 0.0;
        const int N = 12;
        for (int i = 0; i < N; i++) {
            float a = float(i) * 6.2831853 / float(N);
            vec2 o = vec2(cos(a), sin(a)) * w * px;
            float m = textureLod(br_mask, v_uv + o, 0.0).r;
            if (abs(m - m0) > 0.1) { best = max(best, max(m, m0)); cov += 1.0; }
        }
        if (best > 0.0) {
            int g = clamp(int(best * 3.0 + 0.5), 1, 3) - 1;
            vec4 oc = u_outline[g];
            c = mix(c, oc.rgb, oc.a * clamp(cov / 3.0, 0.0, 1.0));
        }
        if (m0 > 0.1) {
            int g = clamp(int(m0 * 3.0 + 0.5), 1, 3) - 1;
            c = mix(c, u_outline[g].rgb, 0.08);
        }
    }
    o_color = vec4(c, 1.0);
}
