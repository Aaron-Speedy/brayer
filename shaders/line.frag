// Line meshes: unlit, fogged.
in vec4 v_col;
in vec3 v_world;
flat in uint v_slot;
layout(location = 0) out vec4 o_color;

void main()
{
    vec3 c = v_col.rgb;
    if (u_fog.w > 0.0) {
        vec3 d = v_world - u_eye.xyz;
        float f = 1.0 - exp(-u_fog.x * exp(-u_fog.z * (u_eye.y - u_fog.y)) * length(d));
        c = mix(c, u_fog_color.rgb, clamp(f, 0.0, 1.0));
    }
    o_color = vec4(c, 0.0);   // a display color: not tone mapped
}
