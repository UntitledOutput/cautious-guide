float vignette_amount(vec2 uv, vec4 shape, vec2 offset)
{
    float edge = length((uv - 0.5 - offset) * shape.zw);
    return clamp((edge - shape.x) / max(shape.y - shape.x, 1e-4), 0.0, 1.0);
}

float view_distance(float depth, mat4 projection)
{
    return depth >= 1.0 ? 1e9 : projection[3][2] / ((depth * 2.0 - 1.0) + projection[2][2]);
}

float dof_amount(float depth, mat4 projection, vec2 range, float level, float edgeBlur)
{
    float dist = view_distance(depth, projection);
    return max(clamp(smoothstep(range.x, range.y, dist) * level, 0.0, 1.0), edgeBlur);
}
