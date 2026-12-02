// An endless grid on y = 0: each pixel's ray meets the plane; lines are
// antialiased by their screen-space width and fade with distance and
// grazing angle. Writes depth, so it sits in the scene.
in vec2 v_uv;
layout(location = 0) out vec4 o_color;

float br_gridline(vec2 p, float step)
{
    vec2 g = p / step;
    vec2 w = fwidth(g);
    vec2 a = abs(fract(g - 0.5) - 0.5) / max(w, 1e-6);
    return 1.0 - min(min(a.x, a.y), 1.0);
}

void main()
{
    vec2 ndc = v_uv * 2.0 - 1.0;
    vec4 p = u_ivp * vec4(ndc, 1.0, 1.0), q = u_ivp * vec4(ndc, 0.5, 1.0);
    vec3 o = p.xyz / p.w, d = q.xyz / q.w - o;
    if (abs(d.y) < 1e-9) discard;
    float t = -o.y / d.y;
    if (t <= 0.0) discard;
    vec3 w = o + d * t;
    vec4 c = u_vp * vec4(w, 1.0);
    float step = u_grid.x;
    float l1 = br_gridline(w.xz, step), l10 = br_gridline(w.xz, step * 10.0);
    float dist = length(w - u_eye.xyz);
    float fade = exp(-dist / (step * 120.0)) * smoothstep(0.0, 0.15, abs(normalize(w - u_eye.xyz).y));
    float a = max(l1 * 0.55, l10) * fade * u_grid_color.a;
    // the axes
    vec2 ax = abs(w.xz) / max(fwidth(w.xz), 1e-6);
    vec3 col = u_grid_color.rgb;
    if (ax.y < 1.0) { col = vec3(0.65, 0.12, 0.1); a = max(a, (1.0 - ax.y) * fade); }
    if (ax.x < 1.0) { col = vec3(0.1, 0.2, 0.7); a = max(a, (1.0 - ax.x) * fade); }
    if (a <= 0.003) discard;
    vec3 cc = col / max(u_env.z, 1e-6);
    if (u_misc.y > 0.0) cc = br_tonemap(cc);
    o_color = vec4(cc * a, a);
    gl_FragDepth = c.z / c.w;
}
