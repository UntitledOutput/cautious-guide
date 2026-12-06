#version 440 core

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uSource;
layout(std140) uniform Params
{
    vec2 uDirection;
};

const float CENTER = 0.22558594;
const vec3 WEIGHTS = vec3(0.31420898, 0.06982422, 0.0031738281);
const vec3 OFFSETS = vec3(1.3846154, 3.2307692, 5.0769231);

void main()
{
    vec2 step = uDirection / vec2(textureSize(uSource, 0));
    vec3 c = texture(uSource, vUV).rgb * CENTER;
    for (int i = 0; i < 3; ++i)
        c += (texture(uSource, vUV + step * OFFSETS[i]).rgb + texture(uSource, vUV - step * OFFSETS[i]).rgb) *
             WEIGHTS[i];
    FragColor = vec4(c, 1.0);
}
