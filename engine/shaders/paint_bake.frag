#version 450 core

layout(std140) uniform Material
{
    float surface;
    float inside;
};

in vec3 vPosition;
in vec3 vNormal;

layout(location = 0) out vec4 oPosition;
layout(location = 1) out vec4 oNormal;

void main()
{
    oPosition = vec4(vPosition, inside);
    oNormal = vec4(normalize(vNormal), 1.0 + surface);
}
