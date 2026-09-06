#version 440 core

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uSource;
layout(std140) uniform Params
{
    vec2 uDirection;
};

const float W[5] = float[](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);

void main()
{
    vec2 step = uDirection / vec2(textureSize(uSource, 0));
    vec3 c = texture(uSource, vUV).rgb * W[0];
    for (int i = 1; i < 5; ++i)
        c += (texture(uSource, vUV + step * float(i)).rgb + texture(uSource, vUV - step * float(i)).rgb) * W[i];
    FragColor = vec4(c, 1.0);
}
