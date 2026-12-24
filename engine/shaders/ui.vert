#version 440 core
layout(location = 0) in vec2 aPosition;
layout(location = 1) in vec2 aUV0;
layout(location = 2) in vec2 aUV1;
layout(location = 3) in vec2 aUV2;
layout(location = 4) in vec4 aColor;

layout(std140) uniform Params
{
    vec2 uHalfCanvas;
    vec2 uAlphaTest;
    vec4 uBlack;
    vec4 uWhite;
    ivec2 uColorCombine;
    ivec2 uAlphaCombine;
    int uTextureCount;
    int uShade;
    vec4 uIndirect;
    int uBehindScene;
};

out vec2 vUV0;
out vec2 vUV1;
out vec2 vUV2;
out vec4 vColor;

void main()
{
    vUV0 = aUV0;
    vUV1 = aUV1;
    vUV2 = aUV2;
    vColor = aColor;
    gl_Position = vec4(aPosition / uHalfCanvas, 0.0, 1.0);
}