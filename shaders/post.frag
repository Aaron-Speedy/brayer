// The HDR picture to display colors: bloom mixed in, tone mapped,
// outlines drawn round outlined nodes; written linear (the target
// accumulates refinement frames, or is the sRGB output).
in vec2 v_uv;
layout(location = 0) out vec4 o_color;
layout(binding = 4) uniform sampler2D br_hdr;
layout(binding = 5) uniform sampler2D br_bloomtex;
layout(binding = 6) uniform sampler2D br_mask;
#ifndef BR_ES
layout(binding = 7) uniform sampler2DMS br_ms;   // (GLES3: resolved before, into br_hdr)
#endif
uniform int u_samples;   // >1: read the multisampled picture, tone mapping each sample
uniform int u_has_bloom;
uniform int u_has_outline;
uniform int u_direct;   // 1: straight to the sRGB output, dithered (not refining)

void main()
{
    vec3 bl = u_has_bloom != 0 ? textureLod(br_bloomtex, v_uv, 0.0).rgb * u_bloom.y : vec3(0.0);
    float bw = u_has_bloom != 0 ? u_bloom.x : 0.0;
    // alpha: how much of the sample is lit (tone mapped) rather than a
    // display color (unlit things, lines, the background), shown as given
    vec3 c;
    float lit = 0.0;
#ifndef BR_ES
    if (u_samples > 1) {
        // the resolve after tone mapping: edges between bright and dark
        // average as they will be seen, not as light
        ivec2 t = ivec2(v_uv * vec2(textureSize(br_ms)));
        c = vec3(0.0);
        for (int i = 0; i < u_samples; i++) {
            vec4 h = texelFetch(br_ms, t, i);
            c += mix(h.rgb, br_tonemap(mix(h.rgb, bl, bw)), clamp(h.a, 0.0, 1.0));
            lit += clamp(h.a, 0.0, 1.0);
        }
        c /= float(u_samples);
        lit /= float(u_samples);
    } else
#endif
    {
        vec4 h = textureLod(br_hdr, v_uv, 0.0);
        c = mix(h.rgb, br_tonemap(mix(h.rgb, bl, bw)), clamp(h.a, 0.0, 1.0));
        lit = clamp(h.a, 0.0, 1.0);
    }
    // grading, on the lit part of the pixel: white balance, saturation,
    // contrast about the middle of the display range, vignette (none of
    // it, and no cost, when the view asks for none)
    if (lit > 0.0 && u_grade.w != 0.0) {
        vec3 g = c * u_gain.rgb;
        float y = dot(g, vec3(0.2126, 0.7152, 0.0722));
        g = max(mix(vec3(y), g, u_grade.x), 0.0);
        vec3 e = br_linear_to_srgb(g);
        e = clamp((e - 0.5) * u_grade.y + 0.5, 0.0, 1.0);
        g = br_srgb_to_linear(e);
        vec2 q = v_uv * 2.0 - 1.0;
        g *= 1.0 - u_grade.z * smoothstep(0.35, 1.45, dot(q, q));
        c = mix(c, g, lit);
    }
    if (u_has_outline != 0) {
        vec2 px = u_viewport.zw;
        float m0 = textureLod(br_mask, v_uv, 0.0).r;
        float w = u_outline_p.x;
        // the strongest group near this pixel that differs from it; four
        // taps first decide whether there can be any (most pixels: none)
        float best = 0.0, cov = 0.0;
        const int N = 12;
        float any4 = abs(textureLod(br_mask, v_uv + vec2(w, 0.0) * px, 0.0).r - m0) + abs(textureLod(br_mask, v_uv - vec2(w, 0.0) * px, 0.0).r - m0)
                   + abs(textureLod(br_mask, v_uv + vec2(0.0, w) * px, 0.0).r - m0) + abs(textureLod(br_mask, v_uv - vec2(0.0, w) * px, 0.0).r - m0)
                   + abs(textureLod(br_mask, v_uv + vec2(w, w) * 0.7 * px, 0.0).r - m0) + abs(textureLod(br_mask, v_uv - vec2(w, w) * 0.7 * px, 0.0).r - m0);
        for (int i = 0; i < N && any4 > 0.0; i++) {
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
    if (u_direct != 0) {
        vec3 e = br_linear_to_srgb(c);
        float n = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5;
        c = br_srgb_to_linear(clamp(e + n / 255.0, 0.0, 1.0));
    }
    o_color = vec4(c, 1.0);
}
