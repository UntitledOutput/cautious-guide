vec2 sample_paint(sampler2D paintMap, vec2 uv)
{
    vec2 paint = textureLod(paintMap, uv, 0.0).rg;
    return vec2(max(paint.x, paint.y), paint.y > paint.x ? 1.0 : 0.0);
}
