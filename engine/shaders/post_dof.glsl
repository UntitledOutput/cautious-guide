float vignette_amount(vec2 uv, vec4 shape, vec2 offset)
{
    float edge = length((uv - 0.5 - offset) * shape.zw);
    return clamp((edge - shape.x) / max(shape.y - shape.x, 1e-4), 0.0, 1.0);
}

float view_distance(float depth, mat4 projection)
{
    return depth >= 1.0 ? 1e9 : projection[3][2] / ((depth * 2.0 - 1.0) + projection[2][2]);
}

vec4 dof_picture(sampler2D halves, vec2 uv, float depth, mat4 projection, vec2 range, float level, float edgeBlur)
{
    float dist = view_distance(depth, projection);
    float amount = clamp((dist - range.x) / max(range.y - range.x, 1e-4), 0.0, 1.0);
    float reach = max(amount, edgeBlur) * level;
    return vec4(textureLod(halves, uv, max(reach - 1.0, 0.0)).rgb, clamp(reach, 0.0, 1.0));
}
