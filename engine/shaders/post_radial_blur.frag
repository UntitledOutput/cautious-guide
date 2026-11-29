#version 440 core

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uSource;
layout(std140) uniform Params
{
    vec2 uCenter;
    float uStrength;
    int uSamples;
};

void main()
{
    float stride = uStrength / float(max(uSamples - 1, 1));
    vec3 sum = vec3(0.0);
    for (int i = 0; i < uSamples; ++i)
        sum += textureLod(uSource, uCenter + (vUV - uCenter) * (1.0 - stride * float(i)), 0.0).rgb;
    FragColor = vec4(sum / float(uSamples), 1.0);
}
