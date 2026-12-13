// Line meshes: each segment a quad width pixels wide, expanded here.
// Six vertices a segment; gl_VertexID / 6 is the segment (the command's
// first is the mesh's first index times 3), its two vertex indices read
// from the index buffer, already absolute.
#ifndef BR_ES
layout(location = 5) in uint a_slot;
#endif

out vec4 v_col;
out vec3 v_world;
flat out uint v_slot;

#ifdef BR_ES
// GLSL ES 3.00: each index position's vertex (position, color) is a texel
// of its own texture, written when the mesh is made.
layout(binding = 18) uniform highp usampler2D br_linedata;
vec3 br_lpos(uint k) { return uintBitsToFloat(br_texel(br_linedata, int(k)).xyz); }
uint br_lrgba(uint k) { return br_texel(br_linedata, int(k)).w; }
#else
layout(std430, binding = 6) readonly buffer BrVerts { float br_vtx[]; };
layout(std430, binding = 7) readonly buffer BrIdx { uint br_idx[]; };
// k: a position in the index buffer
vec3 br_lpos(uint k) { uint i = br_idx[k]; return vec3(br_vtx[i * 8u], br_vtx[i * 8u + 1u], br_vtx[i * 8u + 2u]); }
uint br_lrgba(uint k) { return floatBitsToUint(br_vtx[br_idx[k] * 8u + 7u]); }
#endif

vec4 br_vcol(uint c)
{
    vec4 v = vec4(float(c & 255u), float((c >> 8) & 255u), float((c >> 16) & 255u), float(c >> 24)) / 255.0;
    return vec4(br_srgb_to_linear(v.rgb), v.a);
}

void main()
{
#ifdef BR_ES
    uint a_slot = br_slot_at(BR_ROOT + gl_InstanceID);
#endif
    uint seg = uint(gl_VertexID) / 6u, k = uint(gl_VertexID) % 6u;
    uint ka = seg * 2u, kb = seg * 2u + 1u;
    BrInst I = br_inst_at(a_slot);
    BrMat M = br_mat_at(I.m.x);
    vec4 pa = vec4(br_lpos(ka), 1.0), pb = vec4(br_lpos(kb), 1.0);
    vec3 wa = vec3(dot(I.r0, pa), dot(I.r1, pa), dot(I.r2, pa));
    vec3 wb = vec3(dot(I.r0, pb), dot(I.r1, pb), dot(I.r2, pb));
    vec4 ca = u_vp * vec4(wa, 1.0), cb = u_vp * vec4(wb, 1.0);
    // clip the segment to the near plane (reversed depth: z <= w)
    if (ca.z > ca.w) ca = mix(ca, cb, (ca.z - ca.w) / ((ca.z - ca.w) - (cb.z - cb.w)));
    if (cb.z > cb.w) cb = mix(cb, ca, (cb.z - cb.w) / ((cb.z - cb.w) - (ca.z - ca.w)));
    vec2 sa = ca.xy / ca.w * u_viewport.xy, sb = cb.xy / cb.w * u_viewport.xy;
    vec2 dir = sb - sa;
    dir = dot(dir, dir) > 1e-8 ? normalize(dir) : vec2(1.0, 0.0);
    vec2 nrm = vec2(-dir.y, dir.x) * M.misc.z;   // width / 2 in NDC*size/2 units
    bool b = k == 1u || k == 2u || k == 4u;
    float side = (k == 0u || k == 1u || k == 3u) ? -1.0 : 1.0;
    vec4 c = b ? cb : ca;
    c.xy += (nrm * side + (b ? dir : -dir) * M.misc.z * 0.5) / u_viewport.xy * c.w;
    gl_Position = c;
    v_col = br_vcol(b ? br_lrgba(kb) : br_lrgba(ka)) * M.color * br_unpack(I.m.z);
    v_world = b ? wb : wa;
    v_slot = a_slot;
}
