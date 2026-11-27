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
};

out vec4 FragColor;

vec3 combine(vec3 prev, vec3 next, int mode)
{
    if (mode == 0) return next;
    if (mode == 1) return prev * next;
    if (mode == 2) return min(prev + next, vec3(1.0));
    if (mode == 3) return max(prev - next, vec3(0.0));
    return prev;
}

float combine(float prev, float next, int mode)
{
    if (mode == 0) return next;
    if (mode == 1) return prev * next;
    if (mode == 2) return min(prev + next, 1.0);
    if (mode == 3) return max(prev - next, 0.0);
    return prev;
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
        vec4 r = texture(uTexture0, vUV0);
        if (uTextureCount > 1)
        {
            vec4 t = texture(uTexture1, vUV1);
            r = vec4(combine(r.rgb, t.rgb, uColorCombine.x), combine(r.a, t.a, uAlphaCombine.x));
        }
        if (uTextureCount > 2)
        {
            vec4 t = texture(uTexture2, vUV2);
            r = vec4(combine(r.rgb, t.rgb, uColorCombine.y), combine(r.a, t.a, uAlphaCombine.y));
        }
        c = mix(uBlack, uWhite, r);
    }
    FragColor = c * vColor;
    if (!alpha_passes(FragColor.a))
        discard;
}