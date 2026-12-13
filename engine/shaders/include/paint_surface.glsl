const float surface_floor = 2.0;
const float surface_wall = 3.0;
const float surface_ignored = 4.0;
const float least_inside = 0.75;

bool is_floor(float kind, float up, float floorCos)
{
    if (kind > surface_floor - 0.5)
        return kind < surface_floor + 0.5;
    return up >= floorCos;
}

vec3 texel_edge(ivec2 px, vec3 center, ivec2 step)
{
    ivec2 last = imageSize(positionTex) - 1;
    vec4 ahead = imageLoad(positionTex, min(px + step, last));
    vec4 behind = imageLoad(positionTex, max(px - step, ivec2(0)));
    vec3 a = ahead.w > 0.0 && px + step == min(px + step, last) ? ahead.xyz - center : vec3(0.0);
    vec3 b = behind.w > 0.0 && px - step == max(px - step, ivec2(0)) ? center - behind.xyz : vec3(0.0);
    if (dot(a, a) == 0.0)
        return b;
    if (dot(b, b) == 0.0)
        return a;
    return dot(a, a) < dot(b, b) ? a : b;
}

vec3 texel_area(ivec2 px, vec3 center, mat3 turn)
{
    return cross(turn * texel_edge(px, center, ivec2(1, 0)), turn * texel_edge(px, center, ivec2(0, 1)));
}
