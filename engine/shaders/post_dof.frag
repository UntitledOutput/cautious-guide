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
uniform sampler2D uDepth;
layout(std140) uniform Params
{
    vec4 uFocus;
    vec4 uVignetteShape;
    vec4 uVignetteOffset;
};

void main()
{
    float edgeBlur = vignette_amount(vUV, uVignetteShape, uVignetteOffset.xy) * uVignetteOffset.z;
    float amount = dof_amount(texture(uDepth, vUV).r, proj, uFocus.xy, uFocus.z, edgeBlur);
    FragColor = vec4(texture(uSource, vUV).rgb, amount);
}
