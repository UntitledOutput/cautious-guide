#version 440 core

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uSource;
layout(std140) uniform Params
{
    vec4 uSteps;
    float uIntensity;
};

const float CENTER = 0.375;
const float NEAR = 0.125;
const float FAR = 0.03125;

vec3 around(vec2 offset)
{
    return texture(uSource, vUV + offset).rgb + texture(uSource, vUV - offset).rgb;
}

void main()
{
    vec3 c = texture(uSource, vUV).rgb * CENTER;
    c += (around(uSteps.xy) + around(uSteps.zw)) * NEAR;
    c += (around(uSteps.xy * 2.0) + around(uSteps.zw * 2.0)) * FAR;
    FragColor = vec4(c * uIntensity, 1.0);
}
