#version 440 core
in vec2 vPaintUV;
out vec4 FragColor;

uniform texture2D paintMap;
uniform sampler sRepeat;

void main()
{
    FragColor = vec4(textureLod(sampler2D(paintMap, sRepeat), vPaintUV, 0.0).rg, 0.0, 1.0);
}
