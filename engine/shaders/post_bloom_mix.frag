#version 440 core

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uWide;
uniform sampler2D uNarrow;
layout(std140) uniform Params
{
    vec4 uWideColor;
    vec4 uNarrowColor;
};

void main()
{
    FragColor = vec4(texture(uWide, vUV).rgb * uWideColor.rgb + texture(uNarrow, vUV).rgb * uNarrowColor.rgb, 1.0);
}
