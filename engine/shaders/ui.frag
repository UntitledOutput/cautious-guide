#version 440 core
in vec2 vUV0;
in vec2 vUV1;
in vec2 vUV2;
in vec4 vColor;

uniform sampler2D uTexture0;
uniform sampler2D uTexture1;
uniform sampler2D uTexture2;
uniform sampler2D uSceneDepth;
layout(std140) uniform Params
{
    vec2 uHalfCanvas;
    vec2 uAlphaTest;
    vec4 uBlack;
    vec4 uWhite;
    ivec2 uColorCombine;
    ivec2 uAlphaCombine;
    int uTextureCount;
    int uShade;
    vec4 uIndirect;
    int uBehindScene;
};

out vec4 FragColor;

bool is_indirect(int mode)
{
    return mode >= 9 && mode <= 11;
}

vec3 combine(vec3 a, vec4 t, vec3 f, int mode)
{
    vec3 b = t.rgb;
    if (mode == 0) return mix(a, b, t.a);
    if (mode == 1) return a * b;
    if (mode == 2) return a + b * t.a;
    if (mode == 3) return a + b - 2.0 * a * b;
    if (mode == 4) return mix(b, a, f);
    if (mode == 5) return a - b * t.a;
    if (mode == 6) return min(a / max(vec3(1.0) - b, vec3(0.0001)), vec3(1.0));
    if (mode == 7) return max(vec3(1.0) - (vec3(1.0) - a) / max(b, vec3(0.0001)), vec3(0.0));
    if (mode == 8) return mix(2.0 * a * b, vec3(1.0) - 2.0 * (vec3(1.0) - a) * (vec3(1.0) - b), step(0.5, a));
    return a;
}

float combine_alpha(float a, float b, int mode)
{
    if (mode == 0) return max(a, b);
    if (mode == 1) return min(a, b);
    return a;
}

bool alpha_passes(float a)
{
    int func = int(uAlphaTest.x + 0.5);
    float ref = uAlphaTest.y;
    if (func == 0) return false;
    if (func == 1) return a < ref;
    if (func == 2) return a <= ref;
    if (func == 3) return abs(a - ref) < 0.002;
    if (func == 4) return abs(a - ref) >= 0.002;
    if (func == 5) return a >= ref;
    if (func == 6) return a > ref;
    return true;
}

float scene_gap()
{
    if (uBehindScene == 0)
        return 1.0;
    ivec2 size = textureSize(uSceneDepth, 0);
    ivec2 at = ivec2(gl_FragCoord.xy);
    float open = 0.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
        {
            float weight = (x == 0 ? 2.0 : 1.0) * (y == 0 ? 2.0 : 1.0);
            ivec2 p = clamp(at + ivec2(x, y), ivec2(0), size - 1);
            open += weight * step(1.0, texelFetch(uSceneDepth, p, 0).r);
        }
    return max(open / 8.0 - 1.0, 0.0);
}

void main()
{
    if (uShade == 1)
    {
        float v = texture(uTexture0, vUV0).a;
        float fill = clamp(v * 2.0 - 1.0, 0.0, 1.0);
        float cover = mix(fill, clamp(v * 2.0, 0.0, 1.0), uBlack.a);
        vec3 color = mix(uBlack.rgb, vColor.rgb * uWhite.rgb, mix(1.0, fill, uBlack.a));
        FragColor = vec4(color, cover * vColor.a * uWhite.a * scene_gap());
        return;
    }

    vec4 c = uWhite;
    if (uTextureCount > 0)
    {
        vec2 uv0 = vUV0;
        vec2 uv1 = vUV1;
        vec2 limit = vec2(1.0);
        int warp = -1;
        if (uTextureCount > 1 && is_indirect(uColorCombine.x))
            warp = 0;
        else if (uTextureCount > 2 && is_indirect(uColorCombine.y))
            warp = 1;
        if (warp >= 0)
        {
            vec4 map = warp == 0 ? texture(uTexture1, vUV1) : texture(uTexture2, vUV2);
            vec2 m = map.rg * 2.0 - 1.0;
            vec2 offset = vec2(m.x * uIndirect.z - m.y * uIndirect.w, m.x * uIndirect.w + m.y * uIndirect.z) * uIndirect.xy;
            int mode = warp == 0 ? uColorCombine.x : uColorCombine.y;
            if (warp == 0 || mode == 11)
            {
                uv0 += offset;
                limit.x = map.a;
            }
            if (warp == 1)
            {
                uv1 += offset;
                limit.y = map.a;
            }
        }

        vec4 r = texture(uTexture0, uv0);
        r.a = min(r.a, limit.x);
        vec4 t2 = uTextureCount > 2 ? texture(uTexture2, vUV2) : vec4(1.0);
        if (uTextureCount > 1 && warp != 0)
        {
            vec4 t = texture(uTexture1, uv1);
            t.a = min(t.a, limit.y);
            vec3 f = uTextureCount > 2 ? t2.rgb : vec3(t.a);
            r = vec4(combine(r.rgb, t, f, uColorCombine.x), combine_alpha(r.a, t.a, uAlphaCombine.x));
        }
        if (uTextureCount > 2 && warp != 1)
            r = vec4(combine(r.rgb, t2, vec3(t2.a), uColorCombine.y), combine_alpha(r.a, t2.a, uAlphaCombine.y));
        c = mix(uBlack, uWhite, r);
    }
    FragColor = c * vColor;
    if (!alpha_passes(FragColor.a))
        discard;
    FragColor.a *= scene_gap();
}
