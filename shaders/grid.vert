// The ground grid: a square on y = 0 round the eye, snapped to the grid
// step so lines stay put, wide enough that the lines have faded at its
// edge. Real geometry, so depth testing is early and the sky is skipped.
out vec3 v_world;
void main()
{
    const vec2 c[6] = vec2[](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));
    float R = u_grid.x * 700.0;
    vec2 o = floor(u_eye.xz / u_grid.x) * u_grid.x;
    vec2 p = o + c[gl_VertexID] * R;
    v_world = vec3(p.x, 0.0, p.y);
    gl_Position = u_vp * vec4(v_world, 1.0);
}
