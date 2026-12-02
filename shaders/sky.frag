// The environment as background, where nothing was drawn (depth 0).
//
// A picture environment is drawn from the picture itself, at its own
// resolution: the cube that lights surfaces is small (128 a face, about 81
// texels a radian), while a 1080p view at a 60 degree field sees about
// 935 pixels a radian. Magnified, it is read bicubic (Catmull-Rom, five
// bilinear taps, clamped to the taps so that the sun cannot ring);
// minified, through its mips at the footprint's level.
in vec2 v_uv;
layout(location = 0) out vec4 o_color;
layout(binding = 6) uniform sampler2D br_equirect;
uniform int u_image;   // 1: the environment is a picture
uniform float u_rot;
uniform float u_intensity;

vec3 br_bicubic(vec2 uv, vec2 size)
{
    vec2 sp = uv * size, tp = floor(sp - 0.5) + 0.5, f = sp - tp;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w12 = w1 + w2;
    vec2 t0 = (tp - 1.0) / size, t3 = (tp + 2.0) / size, t12 = (tp + w2 / w12) / size;
    vec3 a = textureLod(br_equirect, vec2(t12.x, t0.y), 0.0).rgb;
    vec3 b = textureLod(br_equirect, vec2(t0.x, t12.y), 0.0).rgb;
    vec3 c = textureLod(br_equirect, t12, 0.0).rgb;
    vec3 d = textureLod(br_equirect, vec2(t3.x, t12.y), 0.0).rgb;
    vec3 e = textureLod(br_equirect, vec2(t12.x, t3.y), 0.0).rgb;
    float wa = w12.x * w0.y, wb = w0.x * w12.y, wc = w12.x * w12.y, wd = w3.x * w12.y, we = w12.x * w3.y;
    vec3 r = (a * wa + b * wb + c * wc + d * wd + e * we) / (wa + wb + wc + wd + we);
    return clamp(r, min(min(a, b), min(min(c, d), e)), max(max(a, b), max(max(c, d), e)));
}

void main()
{
    // the direction from the projection and the camera's rotation only:
    // never from points unprojected near the eye, whose difference loses
    // its precision as the eye goes far from the origin (the sky broke up
    // into facets on zooming out). Columns 2 of the projection carry the
    // refinement jitter; an orthographic view looks straight ahead.
    vec2 ndc = v_uv * 2.0 - 1.0;
    vec3 dv = u_proj[3][3] != 0.0 ? vec3(0.0, 0.0, -1.0)
                                 : vec3((ndc.x + u_proj[2][0]) / u_proj[0][0], (ndc.y + u_proj[2][1]) / u_proj[1][1], -1.0);
    vec3 d = normalize(transpose(mat3(u_view)) * dv);
    vec3 c;
    if (u_image != 0) {
        // brayer's equirect mapping, as the environment bake
        float cr = cos(u_rot), sr = sin(u_rot);
        vec3 r = vec3(cr * d.x + sr * d.z, d.y, -sr * d.x + cr * d.z);
        vec2 uv = vec2(0.5 + atan(r.x, -r.z) / 6.2831853, acos(clamp(r.y, -1.0, 1.0)) / 3.14159265);
        // the footprint, with u taken the short way round the seam
        vec2 dx = dFdx(uv), dy = dFdy(uv);
        dx.x -= round(dx.x);
        dy.x -= round(dy.x);
        vec2 size = vec2(textureSize(br_equirect, 0));
        float texels = max(length(dx * size), length(dy * size));
        c = texels < 1.0 ? br_bicubic(uv, size) : textureGrad(br_equirect, uv, dx, dy).rgb;
        c = c * u_intensity + br_sky_radiance(d, true) - br_sky_radiance(d, false);
    } else {
        c = br_sky_radiance(d, true);
    }
    if (u_misc.y > 0.0) c = br_tonemap(c);
    o_color = vec4(c, 1.0);
}
