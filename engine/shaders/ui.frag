#version 440 core
in vec2 vUV0;
in vec2 vUV1;
in vec2 vUV2;
in vec4 vColor;

uniform sampler2D uTexture0;
uniform sampler2D uTexture1;
uniform sampler2D uTexture2;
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
};

out vec4 FragColor;

bool is_indirect(int mode)
{
    return mode >= 9 && mode <= 11;
}

vec3 combine(vec3 a, vec3 b, vec3 f, int mode)
{
    if (mode == 0) return b;
    if (mode == 1) return a * b;
    if (mode == 2) return min(a + b, vec3(1.0));
    if (mode == 3) return a + b - 2.0 * a * b;
    if (mode == 4) return mix(b, a, f);
    if (mode == 5) return max(a - b, vec3(0.0));
    if (mode == 6) return min(a / max(vec3(1.0) - b, vec3(0.0001)), vec3(1.0));
    if (mode == 7) return max(vec3(1.0) - (vec3(1.0) - a) / max(b, vec3(0.0001)), vec3(0.0));
    if (mode == 8) return mix(2.0 * a * b, vec3(1.0) - 2.0 * (vec3(1.0) - a) * (vec3(1.0) - b), step(0.5, a));
    return a;
}

float combine(float a, float b, float f, int mode)
{
    return combine(vec3(a), vec3(b), vec3(f), mode).x;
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

void main()
{
    if (uShade == 1)
    {
        float v = texture(uTexture0, vUV0).a;
        float fill = clamp(v * 2.0 - 1.0, 0.0, 1.0);
        FragColor = vec4(vColor.rgb * uWhite.rgb, fill * vColor.a * uWhite.a);
        return;
    }

    vec4 c = uWhite;
    if (uTextureCount > 0)
    {
        vec2 uv0 = vUV0;
        vec2 uv1 = vUV1;
        int warp = -1;
        if (uTextureCount > 1 && is_indirect(uColorCombine.x))
            warp = 0;
        else if (uTextureCount > 2 && is_indirect(uColorCombine.y))
            warp = 1;
        if (warp >= 0)
        {
            vec2 m = (warp == 0 ? texture(uTexture1, vUV1).rg : texture(uTexture2, vUV2).rg) * 2.0 - 1.0;
            vec2 offset = vec2(m.x * uIndirect.z - m.y * uIndirect.w, m.x * uIndirect.w + m.y * uIndirect.z) * uIndirect.xy;
            int mode = warp == 0 ? uColorCombine.x : uColorCombine.y;
            if (warp == 0 || mode == 11)
                uv0 += offset;
            if (warp == 1)
                uv1 += offset;
        }

        vec4 r = texture(uTexture0, uv0);
        vec4 t2 = uTextureCount > 2 ? texture(uTexture2, vUV2) : vec4(1.0);
        if (uTextureCount > 1 && warp != 0)
        {
            vec4 t = texture(uTexture1, uv1);
            vec4 f = uTextureCount > 2 ? t2 : vec4(t.a);
            r = vec4(combine(r.rgb, t.rgb, f.rgb, uColorCombine.x), combine(r.a, t.a, f.a, uAlphaCombine.x));
        }
        if (uTextureCount > 2 && warp != 1)
            r = vec4(combine(r.rgb, t2.rgb, vec3(t2.a), uColorCombine.y), combine(r.a, t2.a, t2.a, uAlphaCombine.y));
        c = mix(uBlack, uWhite, r);
    }
    FragColor = c * vColor;
    if (!alpha_passes(FragColor.a))
        discard;
}
