// Meshes: every draw of a pipeline in one multi-draw; a_slot (per
// instance, offset by each command's base instance) names the node.
#ifdef BR_ES
// GLSL ES 3.00: no vertex layout. Each vertex is two texels of
// br_vertices (position, normal; tangent, uv, color), read by its index
// (gl_VertexID; indices are absolute); the node slot from the draw's root.
layout(binding = 19) uniform highp usampler2D br_vertices;
vec3 a_pos;
vec4 a_nrm, a_tan, a_col;
vec2 a_uv;
uint a_slot;
vec4 br_snorm1010102(uint v)
{
    ivec4 c = ivec4(int(v << 22) >> 22, int(v << 12) >> 22, int(v << 2) >> 22, int(v) >> 30);
    return max(vec4(c) / vec4(511.0, 511.0, 511.0, 1.0), -1.0);
}
void br_fetch()
{
    uvec4 t0 = br_texel(br_vertices, gl_VertexID * 2), t1 = br_texel(br_vertices, gl_VertexID * 2 + 1);
    a_pos = uintBitsToFloat(t0.xyz);
    a_nrm = br_snorm1010102(t0.w);
    a_tan = br_snorm1010102(t1.x);
    a_uv = uintBitsToFloat(t1.yz);
    a_col = vec4(uvec4(t1.w, t1.w >> 8, t1.w >> 16, t1.w >> 24) & 255u) / 255.0;
    a_slot = br_slot_at(BR_ROOT + gl_InstanceID);
}
#else
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec4 a_nrm;
layout(location = 2) in vec4 a_tan;
layout(location = 3) in vec2 a_uv;
layout(location = 4) in vec4 a_col;
layout(location = 5) in uint a_slot;
#endif

// identical depth from every program that draws these vertices (the
// prepass and the main pass test depth for equality)
invariant gl_Position;

out vec3 v_world;
out vec3 v_nrm;
out vec4 v_tan;
out vec2 v_uv;
out vec4 v_col;
flat out uint v_slot;

#ifdef BR_SHADOW_PASS
uniform mat4 u_lvp;
#ifdef BR_ES
uniform int u_pancake;   // no depth clamp: casters before the near plane flattened onto it
#endif
#endif

struct br_vert { vec3 world; vec3 normal; vec2 uv; vec4 color; };
vec4 br_params[2];
uint br_slot;
//@VERTEX

void main()
{
#ifdef BR_ES
    br_fetch();
#endif
    BrInst I = br_inst_at(a_slot);
    BrMat M0 = br_mat_at(I.m.x);
    br_slot = a_slot;
    br_params[0] = M0.params[0];
    br_params[1] = M0.params[1];
    vec4 p = vec4(a_pos, 1.0);
    vec3 w = vec3(dot(I.r0, p), dot(I.r1, p), dot(I.r2, p));
    mat3 M = mat3(I.r0.x, I.r1.x, I.r2.x, I.r0.y, I.r1.y, I.r2.y, I.r0.z, I.r1.z, I.r2.z);
    // cofactors: the inverse transpose times the determinant, right for
    // any scale, sign fixed for mirrored transforms
    mat3 C = mat3(cross(M[1], M[2]), cross(M[2], M[0]), cross(M[0], M[1]));
    float det = dot(M[0], C[0]);
    br_vert v;
    v.world = w;
    v.normal = C * a_nrm.xyz * (det < 0.0 ? -1.0 : 1.0);
    v.uv = a_uv;
    v.color = vec4(br_srgb_to_linear(a_col.rgb), a_col.a);
#ifdef BR_VERTEX_HOOK
    br_vertex(v);
#endif
    v_world = v.world;
    v_nrm = v.normal;
    v_tan = vec4(M * a_tan.xyz, a_tan.w * (det < 0.0 ? -1.0 : 1.0));
    v_uv = v.uv;
    v_col = v.color;
    v_slot = a_slot;
#ifdef BR_SHADOW_PASS
    gl_Position = u_lvp * vec4(v.world, 1.0);
#ifdef BR_ES
    if (u_pancake != 0) gl_Position.z = max(gl_Position.z, 0.0);
#endif
#else
    gl_Position = u_vp * vec4(v.world, 1.0);
#endif
}
