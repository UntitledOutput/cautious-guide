#version 440 core

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uSource;
layout(std140) uniform Params
{
    vec4 uDisc;
    vec4 uColor;
    vec4 uRings;
};

void main()
{
    float ring = length((vUV - uDisc.xy) / uDisc.zw) * 3.0;
    if (ring >= 3.0)
        discard;
    int inner = min(int(ring), 2);
    float opacity = mix(uRings[inner], uRings[inner + 1], ring - float(inner));
    FragColor = vec4(textureLod(uSource, vUV, 0.0).rgb * uColor.rgb, uColor.a * opacity);
}
