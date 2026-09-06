#version 440 core

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uAvg;
uniform sampler2D uPrev;
layout(std140) uniform Params
{
    vec4 uParams;
    vec2 uRange;
    float uFixed;
    float uReset;
};

void main()
{
    if (uFixed > 0.0)
    {
        FragColor = vec4(uFixed, 0.0, 0.0, 1.0);
        return;
    }
    float avg = texelFetch(uAvg, ivec2(0), 0).r;
    float target = avg > 1e-4 ? uParams.x / avg : uRange.y;
    target = clamp(target, uRange.x, uRange.y);
    float prev = texelFetch(uPrev, ivec2(0), 0).r;
    if (!(prev > 0.0) || uReset > 0.0)
    {
        FragColor = vec4(target, 0.0, 0.0, 1.0);
        return;
    }
    float rate = clamp(target < prev ? uParams.y : uParams.z, 0.0, 1.0);
    float blend = 1.0 - pow(1.0 - rate, uParams.w);
    FragColor = vec4(clamp(mix(prev, target, blend), uRange.x, uRange.y), 0.0, 0.0, 1.0);
}