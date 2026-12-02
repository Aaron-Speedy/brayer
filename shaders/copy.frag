// The finished picture to the output, dithered by half a step of 8 bits
// in sRGB (no banding in gradients); encoded here when the target is a
// plain one (u_encode), else by the sRGB target itself.
in vec2 v_uv;
layout(location = 0) out vec4 o_color;
layout(binding = 4) uniform sampler2D br_src;
uniform int u_encode;

void main()
{
    vec3 c = textureLod(br_src, v_uv, 0.0).rgb;
    vec3 e = br_linear_to_srgb(c);
    float n = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5;
    e = clamp(e + n / 255.0, 0.0, 1.0);
    o_color = vec4(u_encode != 0 ? e : br_srgb_to_linear(e), 1.0);
}
