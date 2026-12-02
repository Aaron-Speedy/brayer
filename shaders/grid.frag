// An endless grid on y = 0 (see grid.vert): lines antialiased by their
// screen-space width, fading with distance and grazing angle.
in vec3 v_world;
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
    vec3 w = v_world;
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
    o_color = vec4(col * a, a);   // a display color; alpha is masked off
}
