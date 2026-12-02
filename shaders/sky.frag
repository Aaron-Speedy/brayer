// The environment as background, where nothing was drawn (depth 0).
in vec2 v_uv;
layout(location = 0) out vec4 o_color;
layout(binding = 1) uniform samplerCube br_envspec;
uniform int u_image;   // 1: the environment is a picture (level 0 of the cube)

void main()
{
    vec4 p = u_ivp * vec4(v_uv * 2.0 - 1.0, 0.5, 1.0);
    vec4 q = u_ivp * vec4(v_uv * 2.0 - 1.0, 1.0, 1.0);
    vec3 d = normalize(p.xyz / p.w - q.xyz / q.w);
    vec3 c = u_image != 0 ? textureLod(br_envspec, d, 0.0).rgb + br_sky_radiance(d, true) - br_sky_radiance(d, false)
                          : br_sky_radiance(d, true);
    if (u_misc.y > 0.0) c = br_tonemap(c);
    o_color = vec4(c, 1.0);
}
