#version 440 core
#extension GL_GOOGLE_include_directive : require

#include "post_dof.glsl"

in vec2 vUV;
out vec4 FragColor;

layout(std140) uniform Camera
{
    mat4 view;
    mat4 proj;
    mat4 viewProj;
    vec4 camPos;
};

uniform sampler2D uSource;
uniform sampler2D uSoft;
uniform sampler2D uDepth;
layout(std140) uniform Params
{
    vec4 uBalance;
    vec4 uBright;
    vec4 uFade;
    vec4 uGlow;
    vec4 uFocus;
    vec4 uVignetteShape;
    vec4 uVignetteOffset;
};

const vec3 LUMA = vec3(0.299, 0.587, 0.114);
const float MAX_BRIGHTNESS = 10000.0;

float ramp(float value, float start, float end)
{
    return clamp((value - start) / max(end - start, 1e-4), 0.0, 1.0);
}

void main()
{
    vec2 texel = 1.0 / vec2(textureSize(uSource, 0));
    float edgeBlur = vignette_amount(vUV, uVignetteShape, uVignetteOffset.xy) * uVignetteOffset.z;

    vec3 color = vec3(0.0);
    float fade = 0.0;
    float glow = 0.0;
    for (int i = 0; i < 4; ++i)
    {
        vec2 uv = vUV + texel * vec2((i & 1) == 0 ? -1.0 : 1.0, i < 2 ? -1.0 : 1.0);
        float depth = texture(uDepth, uv).r;
        float dist = view_distance(depth, proj);
        vec3 c = texture(uSource, uv).rgb;
        if (uFocus.w > 0.0)
        {
            vec4 soft = dof_picture(uSoft, uv, depth, proj, uFocus.xy, uFocus.z, edgeBlur);
            c = mix(c, soft.rgb, soft.a);
        }
        if (any(isnan(c)) || any(isinf(c)))
            c = vec3(0.0);
        color += clamp(c, vec3(0.0), vec3(MAX_BRIGHTNESS)) * 0.25;
        fade += ramp(dist, uFade.x, uFade.y) * 0.25;
        glow += ramp(dist, uGlow.x, uGlow.y) * 0.25;
    }

    float over = uBright.y > 0.0 ? clamp((dot(color * uBalance.rgb, LUMA) - uBright.x) / uBright.y, 0.0, 1.0) : 0.0;
    float amount = over * mix(uFade.z, uFade.w, fade * fade) + glow * glow * uGlow.z;
    FragColor = vec4(color * max(amount, 0.0) * uBright.z, 1.0);
}
