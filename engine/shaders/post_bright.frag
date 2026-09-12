#version 440 core

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uSource;
uniform sampler2D uExposure;
layout(std140) uniform Params
{
    vec4 uBalance;
    float uThreshold;
};

const vec3 BRIGHT_WEIGHTS = vec3(0.0299, 0.0587, 0.0114);
const float BRIGHT_OFFSET = 0.8;
const float BRIGHT_SCALE = 0.5;

void main()
{
    vec2 texel = 1.0 / vec2(textureSize(uSource, 0));
    
    vec3 c = texture(uSource, vUV + texel * vec2(-0.5, -0.5)).rgb
           + texture(uSource, vUV + texel * vec2(0.5, -0.5)).rgb
           + texture(uSource, vUV + texel * vec2(-0.5, 0.5)).rgb
           + texture(uSource, vUV + texel * vec2(0.5, 0.5)).rgb;

    if (any(isnan(c)) || any(isinf(c)))
        c = vec3(0.0);

    c = clamp(c * 0.25 * texelFetch(uExposure, ivec2(0), 0).r, vec3(0.0), vec3(10000.0));
    float k = clamp(dot(c, BRIGHT_WEIGHTS * uBalance.rgb) * uBalance.a - BRIGHT_OFFSET, 0.0, 1.0);
    FragColor = vec4(c * k * BRIGHT_SCALE, 1.0);
}