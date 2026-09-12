#version 440 core

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uSource;
layout(std140) uniform Params
{
    vec4 uMeter;
    vec2 uDstSize;
    int uFirst;
};

void main()
{
    ivec2 p = ivec2(gl_FragCoord.xy);
    float sum = 0.0;
    if (uFirst != 0)
    {
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x)
            {
                vec2 uv = (vec2(p) + (vec2(x, y) + 0.5) / 4.0) / uDstSize * uMeter.zw + uMeter.xy;
                vec3 c = textureLod(uSource, uv, 0.0).rgb;
                float l = dot(c, vec3(0.299, 0.587, 0.114));
                sum += l <= 10.0 ? l : 0.0;
            }
    }
    else
    {
        ivec2 size = textureSize(uSource, 0);
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x)
                sum += texelFetch(uSource, min(p * 4 + ivec2(x, y), size - 1), 0).r;
    }
    FragColor = vec4(sum / 16.0, 0.0, 0.0, 1.0);
}