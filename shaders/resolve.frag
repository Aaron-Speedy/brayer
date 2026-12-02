// MSAA resolve of the HDR target, each sample weighted by 1/(1 + its
// brightness): bright edges resolve as the tone mapper will show them
// (no ringing of highlights against dark), then unweighted again.
layout(location = 0) out vec4 o_color;
layout(binding = 5) uniform sampler2DMS br_ms;
uniform int u_samples;

void main()
{
    ivec2 t = ivec2(gl_FragCoord.xy);
    vec3 s = vec3(0.0);
    float w = 0.0, a = 0.0;
    for (int i = 0; i < u_samples; i++) {
        vec4 c = texelFetch(br_ms, t, i);
        float k = 1.0 / (1.0 + max(c.r, max(c.g, c.b)) * u_env.z);
        s += c.rgb * k;
        w += k;
        a += c.a;
    }
    o_color = vec4(s / w, a / float(u_samples));
}
