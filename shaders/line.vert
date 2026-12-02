// Line meshes: each segment a quad width pixels wide, expanded here.
// Six vertices a segment; gl_VertexID / 6 is the segment (the command's
// first is the mesh's first index times 3), its two vertex indices read
// from the index buffer, already absolute.
layout(std430, binding = 6) readonly buffer BrVerts { float br_vtx[]; };
layout(std430, binding = 7) readonly buffer BrIdx { uint br_idx[]; };
layout(location = 5) in uint a_slot;

out vec4 v_col;
out vec3 v_world;
flat out uint v_slot;

vec3 br_vpos(uint i) { return vec3(br_vtx[i * 8u], br_vtx[i * 8u + 1u], br_vtx[i * 8u + 2u]); }

vec4 br_vcol(uint i)
{
    uint c = floatBitsToUint(br_vtx[i * 8u + 7u]);
    vec4 v = vec4(float(c & 255u), float((c >> 8) & 255u), float((c >> 16) & 255u), float(c >> 24)) / 255.0;
    return vec4(br_srgb_to_linear(v.rgb), v.a);
}

void main()
{
    uint seg = uint(gl_VertexID) / 6u, k = uint(gl_VertexID) % 6u;
    uint ia = br_idx[seg * 2u], ib = br_idx[seg * 2u + 1u];
    BrInst I = br_inst[a_slot];
    BrMat M = br_mats[I.m.x];
    vec4 pa = vec4(br_vpos(ia), 1.0), pb = vec4(br_vpos(ib), 1.0);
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
    v_col = (b ? br_vcol(ib) : br_vcol(ia)) * M.color * br_unpack(I.m.z);
    v_world = b ? wb : wa;
    v_slot = a_slot;
}
