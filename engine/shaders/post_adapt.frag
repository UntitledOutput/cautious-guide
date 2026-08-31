#version 440 core

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uAvg;
uniform sampler2D uPrev;
uniform vec4 uParams;
uniform vec2 uRange;
uniform float uFixed;

void main()
{
    if (uFixed > 0.0)
    {
        FragColor = vec4(uFixed, 0.0, 0.0, 1.0);
        return;
    }
    float avg = exp2(texelFetch(uAvg, ivec2(0), 0).r);
    float target = uParams.y * pow(uParams.x / max(avg, 1e-4), uParams.z);
    target = clamp(target, uRange.x, uRange.y);
    float prev = texelFetch(uPrev, ivec2(0), 0).r;
    if (!(prev > 0.0) || uParams.w >= 1.0)
        prev = target;
    FragColor = vec4(mix(prev, target, uParams.w), 0.0, 0.0, 1.0);
}
