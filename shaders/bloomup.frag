// Bloom, up: a 3x3 tent of the smaller level, added onto the larger.
in vec2 v_uv;
layout(location = 0) out vec4 o_color;
layout(binding = 4) uniform sampler2D br_src;
uniform vec2 u_src_px;

void main()
{
    vec2 o = u_src_px;
    vec3 s = textureLod(br_src, v_uv, 0.0).rgb * 4.0;
    s += (textureLod(br_src, v_uv + vec2(-o.x, 0.0), 0.0).rgb + textureLod(br_src, v_uv + vec2(o.x, 0.0), 0.0).rgb +
          textureLod(br_src, v_uv + vec2(0.0, -o.y), 0.0).rgb + textureLod(br_src, v_uv + vec2(0.0, o.y), 0.0).rgb) * 2.0;
    s += textureLod(br_src, v_uv + vec2(-o.x, -o.y), 0.0).rgb + textureLod(br_src, v_uv + vec2(o.x, -o.y), 0.0).rgb +
         textureLod(br_src, v_uv + vec2(-o.x, o.y), 0.0).rgb + textureLod(br_src, v_uv + vec2(o.x, o.y), 0.0).rgb;
    o_color = vec4(s / 16.0, 1.0);
}
