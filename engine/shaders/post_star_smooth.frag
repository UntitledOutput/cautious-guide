#version 440 core

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uSource;
layout(std140) uniform Params
{
    vec2 uDirection;
};

const float CENTER = 0.375;
const float SIDE = 0.3125;
const float OFFSET = 1.2;

void main()
{
    vec2 step = uDirection * OFFSET / vec2(textureSize(uSource, 0));
    vec3 c = texture(uSource, vUV).rgb * CENTER;
    c += (texture(uSource, vUV + step).rgb + texture(uSource, vUV - step).rgb) * SIDE;
    FragColor = vec4(c, 1.0);
}
