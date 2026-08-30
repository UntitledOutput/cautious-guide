#version 440 core

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uSource;
uniform float uThreshold;

void main()
{
    vec2 texel = 1.0 / vec2(textureSize(uSource, 0));
    vec3 c = texture(uSource, vUV + texel * vec2(-0.5, -0.5)).rgb
           + texture(uSource, vUV + texel * vec2(0.5, -0.5)).rgb
           + texture(uSource, vUV + texel * vec2(-0.5, 0.5)).rgb
           + texture(uSource, vUV + texel * vec2(0.5, 0.5)).rgb;
    c *= 0.25;
    float l = max(c.r, max(c.g, c.b));
    float k = max(l - uThreshold, 0.0) / max(l, 1e-4);
    FragColor = vec4(c * k, 1.0);
}