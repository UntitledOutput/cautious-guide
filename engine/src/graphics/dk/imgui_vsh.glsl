#version 460

layout(location = 0) in vec2 inPosition;
layout(location = 1) in vec2 inUv;
layout(location = 2) in vec4 inColor;

layout(location = 0) out vec2 outUv;
layout(location = 1) out vec4 outColor;

layout(std140, binding = 0) uniform Screen
{
    vec4 scaleOffset;
};

void main()
{
    outUv = inUv;
    outColor = inColor;
    gl_Position = vec4(inPosition * scaleOffset.xy + scaleOffset.zw, 0.0, 1.0);
}
