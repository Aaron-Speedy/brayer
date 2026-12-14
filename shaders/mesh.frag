// Surfaces: the material read, the app's surface code, lit by the sun
// (shadowed), the clustered lights and the environment; fogged; written
// tone mapped (direct) or as HDR. Variants by defines:
//   BR_DEPTH_ONLY    shadow map and prepass: only alpha testing
//   BR_OUTLINE_PASS  the outline mask: the node's outline group
//   BR_MASK          alpha testing
//   BR_PREVIEW       the first picture while the others compile: base
//                    color, the sun unshadowed and the ambient light; no
//                    material code; alpha testing and blending uniforms.
//                    It compiles in a third of the time.
// Blending is a uniform (u_blend), not a variant. Texture reads are each
// written once, in loops whose counts are the material's: compilers inline
// and unroll everything else, and a read written five times over three
// sides and eight samplers made this shader take half a second to compile.
in vec3 v_world;
in vec3 v_nrm;
in vec4 v_tan;
in vec2 v_uv;
in vec4 v_col;
flat in uint v_slot;

layout(location = 0) out vec4 o_color;

layout(binding = 0) uniform sampler2DArrayShadow br_shadowmap;
layout(binding = 1) uniform samplerCube br_envspec;
layout(binding = 2) uniform sampler2D br_dfg;
layout(binding = 3) uniform sampler2D br_aotex;
layout(binding = 4) uniform sampler2DShadow br_spotmap;
layout(binding = 8) uniform sampler2DArray br_ts0;
layout(binding = 9) uniform sampler2DArray br_ts1;
layout(binding = 10) uniform sampler2DArray br_ts2;
layout(binding = 11) uniform sampler2DArray br_ts3;
layout(binding = 12) uniform sampler2DArray br_tl0;
layout(binding = 13) uniform sampler2DArray br_tl1;
layout(binding = 14) uniform sampler2DArray br_tl2;
layout(binding = 15) uniform sampler2DArray br_tl3;
uniform int u_blend;   // premultiplied output for blending
#ifdef BR_PREVIEW
uniform int u_mask;    // alpha testing
#endif

struct br_surf {
    vec3 world; vec3 normal; vec3 view; vec2 uv; vec4 color;
    float metallic, roughness, occlusion; vec3 emissive; bool unlit;
};
vec4 br_params[2];
uint br_slot;

// For material code (see br_shader_make), the light as brayer's lighting
// sees it: the direction toward the sun (unit; zero without one), the
// sun's light (color times intensity; zero without one), how much of it
// reaches a point (1 lit .. 0 in shadow; 1 in passes without lighting),
// and the environment's diffuse light for a normal.
vec3 br_sun_dir() { return u_sun_dir.w > 0.0 ? u_sun_dir.xyz : vec3(0.0); }
vec3 br_sun_light() { return u_sun_dir.w > 0.0 ? u_sun_color.rgb : vec3(0.0); }
float br_sun_shadow(vec3 world, vec3 normal);
vec3 br_ambient(vec3 normal) { return br_sh(normal); }
//@SURFACE

// A texture from the arrays; gradients are taken by the caller, outside
// any branch that differs between pixels.
vec4 br_tex(uint ref, vec3 c, vec2 dx, vec2 dy)
{
    uint cls = (ref >> 16) & 3u;
    c.z = float(ref & 0xffffu);
    if ((ref & (1u << 20)) != 0u) {
        if (cls == 0u) return textureGrad(br_ts0, c, dx, dy);
        if (cls == 1u) return textureGrad(br_ts1, c, dx, dy);
        if (cls == 2u) return textureGrad(br_ts2, c, dx, dy);
        return textureGrad(br_ts3, c, dx, dy);
    }
    if (cls == 0u) return textureGrad(br_tl0, c, dx, dy);
    if (cls == 1u) return textureGrad(br_tl1, c, dx, dy);
    if (cls == 2u) return textureGrad(br_tl2, c, dx, dy);
    return textureGrad(br_tl3, c, dx, dy);
}

// A material texture by uv, or by world position from three sides.
struct br_uvs { vec2 uv, dx, dy; vec2 px, py, pz; vec2 dxx, dxy, dyx, dyy, dzx, dzy; vec3 w; bool tri; };

br_uvs br_uv_setup(BrMat M, vec3 n)
{
    br_uvs u;
    u.uv = v_uv;
    u.dx = dFdx(v_uv);
    u.dy = dFdy(v_uv);
    u.tri = (floatBitsToUint(M.misc.w) & 8u) != 0u;
    float k = 1.0 / max(M.misc.y, 1e-4);
    vec3 p = v_world * k;
    u.px = p.zy; u.py = p.xz; u.pz = p.xy;
    vec3 dpx = dFdx(p), dpy = dFdy(p);
    u.dxx = dpx.zy; u.dxy = dpy.zy; u.dyx = dpx.xz; u.dyy = dpy.xz; u.dzx = dpx.xy; u.dzy = dpy.xy;
    vec3 w = abs(n);
    w = w * w; w = w * w;
    w /= w.x + w.y + w.z;
    // sides that add under 2% are left out: a floor or a wall reads one
    // projection, not three (derivatives are taken above, so the branches
    // in br_mtex are safe)
    w = max(w - 0.02, 0.0);
    u.w = w / (w.x + w.y + w.z);
    return u;
}

vec4 br_mtex(uint ref, br_uvs u)
{
    vec4 r = vec4(0.0);
    for (int i = 0; i < (u.tri ? 3 : 1); i++) {
        vec3 c; vec2 dx, dy; float w;
        if (!u.tri) { c = vec3(u.uv, 0.0); dx = u.dx; dy = u.dy; w = 1.0; }
        else if (i == 0) { c = vec3(u.px, 0.0); dx = u.dxx; dy = u.dxy; w = u.w.x; }
        else if (i == 1) { c = vec3(u.py, 0.0); dx = u.dyx; dy = u.dyy; w = u.w.y; }
        else { c = vec3(u.pz, 0.0); dx = u.dzx; dy = u.dzy; w = u.w.z; }
        if (!u.tri) return br_tex(ref, c, dx, dy);
        if (w > 0.0) r += br_tex(ref, c, dx, dy) * w;
    }
    return r;
}

#if !defined(BR_DEPTH_ONLY) && !defined(BR_OUTLINE_PASS) && !defined(BR_PREVIEW)

// The sun's shadow: the cascade by view depth, the point pushed out along
// the normal by a texel, a 5x5 tent filter in 9 bilinear compares
// (Castano's filter, as in The Witness).
float br_shadow_cascade(int c, vec3 p)
{
    vec4 s = u_shadow[c] * vec4(p, 1.0);
    vec2 uv = s.xy * 0.5 + 0.5;
    float z = s.z;
    if (z >= 1.0) return 1.0;
    float inv = u_shadowp.x, size = 1.0 / inv;
    vec2 t = uv * size;
    vec2 b = floor(t + 0.5);
    float sx = t.x + 0.5 - b.x, sy = t.y + 0.5 - b.y;
    b -= 0.5;
    b *= inv;
    float uw0 = 4.0 - 3.0 * sx, uw1 = 7.0, uw2 = 1.0 + 3.0 * sx;
    float u0 = (3.0 - 2.0 * sx) / uw0 - 2.0, u1 = (3.0 + sx) / uw1, u2 = sx / uw2 + 2.0;
    float vw0 = 4.0 - 3.0 * sy, vw1 = 7.0, vw2 = 1.0 + 3.0 * sy;
    float w0 = (3.0 - 2.0 * sy) / vw0 - 2.0, w1 = (3.0 + sy) / vw1, w2 = sy / vw2 + 2.0;
    float L = float(c), r = 0.0;
    r += uw0 * vw0 * texture(br_shadowmap, vec4(b + vec2(u0, w0) * inv, L, z));
    r += uw1 * vw0 * texture(br_shadowmap, vec4(b + vec2(u1, w0) * inv, L, z));
    r += uw2 * vw0 * texture(br_shadowmap, vec4(b + vec2(u2, w0) * inv, L, z));
    r += uw0 * vw1 * texture(br_shadowmap, vec4(b + vec2(u0, w1) * inv, L, z));
    r += uw1 * vw1 * texture(br_shadowmap, vec4(b + vec2(u1, w1) * inv, L, z));
    r += uw2 * vw1 * texture(br_shadowmap, vec4(b + vec2(u2, w1) * inv, L, z));
    r += uw0 * vw2 * texture(br_shadowmap, vec4(b + vec2(u0, w2) * inv, L, z));
    r += uw1 * vw2 * texture(br_shadowmap, vec4(b + vec2(u1, w2) * inv, L, z));
    r += uw2 * vw2 * texture(br_shadowmap, vec4(b + vec2(u2, w2) * inv, L, z));
    return r / 144.0;
}

float br_shadow(vec3 world, vec3 n, float NoL)
{
    if (u_sun_color.w == 0.0) return 1.0;
    float vz = dot(world - u_eye.xyz, u_fwd.xyz);
    int nc = int(u_shadowp.y);
    if (vz > u_splits[nc - 1]) return 1.0;
    int c = 0;
    while (c < nc - 1 && vz > u_splits[c]) c++;
    float k = u_texel[c] * u_shadowp.z * (1.0 + 2.0 * sqrt(max(1.0 - NoL * NoL, 0.0)));
    // the last cascade fades out over its last tenth; the next cascade is
    // blended in near a split (no seam): a second cascade read in the same
    // loop (one call written, not two)
    float end = u_splits[nc - 1];
    float f = c == nc - 1 ? 0.0 : smoothstep(u_splits[c] * 0.9, u_splits[c], vz);
    float s = 1.0, s1 = 1.0;
    for (int i = 0; i < (f > 0.0 ? 2 : 1); i++) {
        float r = br_shadow_cascade(c + i, world + n * (i == 0 ? k : k * u_texel[c + 1] / u_texel[c]));
        if (i == 0) s = r; else s1 = r;
    }
    if (c == nc - 1) return mix(s, 1.0, smoothstep(end * 0.9, end, vz));
    return f > 0.0 ? mix(s, s1, f) : s;
}

struct br_pbr { vec3 n, v, dc, f0; float a, NoV, ecomp; };

vec3 br_direct(br_pbr P, vec3 l, vec3 radiance)
{
    float NoL = dot(P.n, l);
    if (NoL <= 0.0) return vec3(0.0);
    vec3 h = normalize(P.v + l);
    float NoH = clamp(dot(P.n, h), 0.0, 1.0), LoH = clamp(dot(l, h), 0.0, 1.0);
    float D = br_D_GGX(NoH, P.a), V = br_V_SmithGGXCorrelated(P.NoV, NoL, P.a);
    vec3 F = br_F_Schlick(P.f0, LoH);
    vec3 spec = D * V * F * P.ecomp;
    return (P.dc / BR_PI + spec) * radiance * NoL;
}

vec3 br_shade(br_surf s, float ao_screen)
{
    br_pbr P;
    P.n = s.normal;
    P.v = s.view;
    P.NoV = max(dot(P.n, P.v), 1e-4);
    float pr = clamp(s.roughness, 0.045, 1.0);
    P.a = pr * pr;
    float refl = s.color.a;   // (reflectance travels in alpha here; see main)
    P.dc = s.color.rgb * (1.0 - s.metallic);
    P.f0 = mix(vec3(0.16 * refl * refl), s.color.rgb, s.metallic);
    vec2 dfg = textureLod(br_dfg, vec2(P.NoV, pr), 0.0).rg;
    P.ecomp = 1.0 + P.f0.g * (1.0 / max(dfg.x + dfg.y, 1e-4) - 1.0);
    vec3 c = vec3(0.0);
    // the sun
    if (u_sun_dir.w > 0.0) {
        vec3 l = u_sun_dir.xyz;
        float NoL = dot(P.n, l);
        if (NoL > 0.0) c += br_direct(P, l, u_sun_color.rgb * br_shadow(s.world, P.n, NoL));
    }
    // the cluster's lights
    float vz = dot(s.world - u_eye.xyz, u_fwd.xyz);
    ivec3 q;
    q.x = clamp(int(gl_FragCoord.x / u_cluster2.y), 0, int(u_cluster.x) - 1);
    q.y = clamp(int(gl_FragCoord.y / u_cluster2.z), 0, int(u_cluster.y) - 1);
    q.z = clamp(int(log(max(vz, 1e-4)) * u_cluster.w + u_cluster2.w), 0, int(u_cluster.z) - 1);
    uvec2 cl = br_cluster_at((q.z * int(u_cluster.y) + q.y) * int(u_cluster.x) + q.x);
    for (uint i = 0u; i < cl.y; i++) {
        BrLight L = br_light_at(br_lidx_at(cl.x + i));
        vec3 d = L.pos.xyz - s.world;
        float d2 = max(dot(d, d), 1e-4);
        float f = d2 * L.pos.w;
        float win = clamp(1.0 - f * f, 0.0, 1.0);
        vec3 l = d * inversesqrt(d2);
        float att = win * win / d2;
        if (L.color.w > 1.5) {   // spot
            float cd = dot(-l, L.dir.xyz);
            float sa = clamp(cd * L.spot.x + L.spot.y, 0.0, 1.0);
            att *= sa * sa;
        }
        if (att > 0.0 && L.shadow.w > 0.0) {
            // the light's shadow tile in the atlas: a spot's one, or the
            // cube face of a point light that faces this point; pushed out
            // along the normal by about a texel here, 3x3 tent in 4 taps
            int tile = int(L.shadow.x);
            if (L.color.w < 1.5) {
                vec3 a = abs(-d);
                int f = a.x >= a.y && a.x >= a.z ? (d.x > 0.0 ? 1 : 0) : a.y >= a.z ? (d.y > 0.0 ? 3 : 2) : (d.z > 0.0 ? 5 : 4);
                tile += f;
            }
            float k = sqrt(d2) * L.dir.w * (1.0 + 2.0 * sqrt(max(1.0 - dot(P.n, l) * dot(P.n, l), 0.0)));
            vec4 sp = br_shadowmats[tile] * vec4(s.world + P.n * k, 1.0);
            vec3 q3 = sp.xyz / sp.w;
            vec2 uv = q3.xy * 0.5 + 0.5;
            if (all(greaterThan(uv, vec2(0.0))) && all(lessThan(uv, vec2(1.0))) && q3.z < 1.0) {
                vec2 t = (vec2(float(tile % 4), float(tile / 4)) + uv) * 0.25, o = vec2(0.5) * u_shadowp.w;
                float sh = texture(br_spotmap, vec3(t + vec2(-o.x, -o.y), q3.z)) + texture(br_spotmap, vec3(t + vec2(o.x, -o.y), q3.z))
                         + texture(br_spotmap, vec3(t + vec2(-o.x, o.y), q3.z)) + texture(br_spotmap, vec3(t + vec2(o.x, o.y), q3.z));
                att *= sh * 0.25;
            }
        }
        if (att > 0.0) c += br_direct(P, l, L.color.rgb * att);
    }
    // the environment
    float ao = min(s.occlusion, ao_screen);
    vec3 E = P.f0 * dfg.x + dfg.y;
    vec3 r = reflect(-P.v, P.n);
    vec3 spec = textureLod(br_envspec, r, pr * u_env.x).rgb;
    float sao = clamp(pow(P.NoV + ao, exp2(-16.0 * P.a - 1.0)) - 1.0 + ao, 0.0, 1.0);
    c += P.dc * br_sh(P.n) * ao + spec * E * P.ecomp * sao;
    return c;
}

float br_sun_shadow(vec3 world, vec3 normal)
{
    float NoL = dot(normal, u_sun_dir.xyz);
    return u_sun_dir.w > 0.0 && NoL > 0.0 ? br_shadow(world, normal, NoL) : 0.0;
}

vec3 br_apply_fog(vec3 c, vec3 world)
{
    if (u_fog.w == 0.0) return c;
    vec3 d = world - u_eye.xyz;
    float dist = length(d), dy = d.y, k = u_fog.z;
    float base = u_fog.x * exp(-k * (u_eye.y - u_fog.y));
    float t = abs(k * dy) > 1e-4 ? (1.0 - exp(-k * dy)) / (k * dy) : 1.0;
    float f = 1.0 - exp(-base * t * dist);
    vec3 fc = u_fog_color.rgb;
    if (u_sun_dir.w > 0.0) fc += u_sun_color.rgb * 0.08 * pow(max(dot(d / dist, u_sun_dir.xyz), 0.0), 8.0);
    return mix(c, fc, clamp(f, 0.0, 1.0));
}
#else
float br_sun_shadow(vec3 world, vec3 normal) { return 1.0; }
#endif

#ifdef BR_PREVIEW
void main()
{
    BrInst I = br_inst_at(v_slot);
    BrMat M = br_mat_at(I.m.x);
    vec3 n = normalize(v_nrm);
    if (!gl_FrontFacing) n = -n;
    vec4 base = M.color * v_col * br_unpack(I.m.z);
    if (M.tex.x != 0u) base *= br_mtex(M.tex.x, br_uv_setup(M, n));
    if (u_mask != 0 && base.a < M.emissive.w) discard;
    vec3 c = base.rgb;
    float lit = 0.0;
    if ((floatBitsToUint(M.misc.w) & 1u) == 0u) {
        vec3 dc = base.rgb * (1.0 - M.pbr.x);
        float NoL = max(dot(n, u_sun_dir.xyz), 0.0);
        // (reflections: the ambient light seen in the mirror direction)
        vec3 f0 = mix(vec3(0.04), base.rgb, M.pbr.x), V = normalize(u_eye.xyz - v_world);
        c = dc * br_sh(n) + f0 * br_sh(reflect(-V, n)) + (u_sun_dir.w > 0.0 ? dc / BR_PI * u_sun_color.rgb * NoL : vec3(0.0));
        if (u_misc.y > 0.0) c = br_tonemap(c + M.emissive.rgb);
        lit = 1.0;
    } else
        c += M.emissive.rgb;
    o_color = u_blend != 0 ? vec4(c * base.a, base.a) : vec4(c, lit);
}
#else
void main()
{
    BrInst I = br_inst_at(v_slot);
    BrMat M = br_mat_at(I.m.x);
    br_slot = v_slot;
    br_params[0] = M.params[0];
    br_params[1] = M.params[1];
#ifdef BR_OUTLINE_PASS
    o_color = vec4(float((I.m.y >> 4) & 3u) / 3.0, 0.0, 0.0, 1.0);
    return;
#else
    uint mflags = floatBitsToUint(M.misc.w);
    vec3 n = normalize(v_nrm);
    if (!gl_FrontFacing) n = -n;
    br_uvs U = br_uv_setup(M, n);
    vec4 base = M.color * v_col * br_unpack(I.m.z);
#ifdef BR_DEPTH_ONLY
    if (M.tex.x != 0u) base *= br_mtex(M.tex.x, U);
#else
    // the material's textures (base, metal-rough, normal, occlusion,
    // emission), up to the last one it has, through one br_mtex
    vec4 T0 = vec4(1.0), T1 = vec4(1.0), T2 = vec4(1.0), T3 = vec4(1.0), T4 = vec4(1.0);
    int nt = M.tex2.x != 0u ? 5 : M.tex.w != 0u ? 4 : M.tex.z != 0u ? 3 : M.tex.y != 0u ? 2 : M.tex.x != 0u ? 1 : 0;
    for (int k = 0; k < nt; k++) {
        uint ref = k == 0 ? M.tex.x : k == 1 ? M.tex.y : k == 2 ? M.tex.z : k == 3 ? M.tex.w : M.tex2.x;
        if (ref == 0u) continue;
        vec4 t = br_mtex(ref, U);
        if (k == 0) T0 = t; else if (k == 1) T1 = t; else if (k == 2) T2 = t; else if (k == 3) T3 = t; else T4 = t;
    }
    base *= T0;
#endif
#if defined(BR_MASK) || defined(BR_DEPTH_ONLY)
#ifdef BR_MASK
    if (base.a < M.emissive.w) discard;
#endif
#endif
#ifdef BR_DEPTH_ONLY
#ifdef BR_SURFACE_HOOK
    br_surf s0;
    s0.world = v_world; s0.normal = n; s0.view = vec3(0.0, 0.0, 1.0); s0.uv = v_uv; s0.color = base;
    s0.metallic = 0.0; s0.roughness = 1.0; s0.occlusion = 1.0; s0.emissive = vec3(0.0); s0.unlit = true;
    br_surface(s0);
#endif
    o_color = vec4(0.0);
#else
    br_surf s;
    s.world = v_world;
    s.view = normalize(u_eye.xyz - v_world);
    s.uv = v_uv;
    s.metallic = M.pbr.x;
    s.roughness = M.pbr.y;
    s.occlusion = 1.0;
    if (M.tex.y != 0u) {
        vec4 mr = T1;
        s.roughness *= mr.g;
        s.metallic *= mr.b;
    }
    if (M.tex.z != 0u) {
        vec3 tn = T2.xyz * 2.0 - 1.0;
        tn.xy *= M.pbr.w;
        vec3 t = v_tan.xyz - n * dot(n, v_tan.xyz);
        if (dot(t, t) > 1e-12) {
            t = normalize(t);
            vec3 b = cross(n, t) * (v_tan.w < 0.0 ? -1.0 : 1.0);
            n = normalize(t * tn.x + b * tn.y + n * max(tn.z, 1e-3));
        }
    }
    if (M.tex.w != 0u) s.occlusion = 1.0 + M.misc.x * (T3.r - 1.0);
    s.emissive = M.emissive.rgb;
    if (M.tex2.x != 0u) s.emissive *= T4.rgb;
    s.normal = n;
    s.color = base;
    s.unlit = (mflags & 1u) != 0u;
#ifdef BR_SURFACE_HOOK
    br_surface(s);
#endif
    // keep the normal facing the eye after maps and hooks
    if (dot(s.normal, s.view) < 0.0) s.normal = normalize(s.normal - s.view * (dot(s.normal, s.view) * 1.01));
    float alpha = s.color.a;
    // Display colors (unlit) are shown exactly as given: in the HDR target
    // alpha is the tone mapper's weight, 0 for them (see post.frag)
    vec3 c;
    float lit = 1.0;
    if (s.unlit) {
        c = s.color.rgb;
        lit = 0.0;
    } else {
        float ao = 1.0;
        if (u_misc.w > 0.0) {
            float a = texture(br_aotex, gl_FragCoord.xy * u_viewport.zw).r;
            ao = mix(1.0, a, u_env.w);
        }
        s.color.a = M.pbr.z;
        c = br_shade(s, ao);
    }
    c += s.emissive;
    c = br_apply_fog(c, s.world);
    if (u_misc.y > 0.0 && lit > 0.0) c = br_tonemap(c);   // direct: straight to the output
    o_color = u_blend != 0 ? vec4(c * alpha, alpha) : vec4(c, lit);
#endif
#endif
}
#endif
