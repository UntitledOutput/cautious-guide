#version 440 core

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uSource;
layout(std140) uniform Params
{
    float uThreshold;
};

const vec3 LUMA = vec3(0.3, 0.59, 0.11);
const float MAX_BRIGHTNESS = 65504.0;

void main()
{
    vec3 c = texture(uSource, vUV).rgb;
    bool bright = dot(c, LUMA) > uThreshold;
    FragColor = vec4(bright ? min(c, vec3(MAX_BRIGHTNESS)) : vec3(0.0), 1.0);
}
