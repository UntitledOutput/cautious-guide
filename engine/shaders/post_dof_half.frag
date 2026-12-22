#version 440 core

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uSource;
layout(std140) uniform Params
{
    vec2 uSize;
};

void main()
{
    vec2 reach = 0.5 / uSize;
    vec3 c = texture(uSource, vUV + reach).rgb;
    c += texture(uSource, vUV - reach).rgb;
    c += texture(uSource, vUV + vec2(reach.x, -reach.y)).rgb;
    c += texture(uSource, vUV + vec2(-reach.x, reach.y)).rgb;
    FragColor = vec4(c * 0.25, 1.0);
}
