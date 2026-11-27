#version 440 core

in vec2 vUV;
out vec4 FragColor;

layout(std140) uniform Camera
{
    mat4 view;
    mat4 proj;
    mat4 viewProj;
    vec4 camPos;
};

layout(std140) uniform Scene
{
    vec4 sunDirection;
    vec4 sunColor;
    vec4 skyColor;
    vec4 groundColor;
    vec4 fogColor;
    vec4 fogParams;
    mat4 shadowViewProj;
    vec4 shadowParams;
    vec4 fog2Color;
    vec4 fog2Params;
    vec4 cloudParams;
    vec4 cloudScroll;
    vec4 blobShadow;
    vec4 blobParams;
    vec4 ccParams;
    vec4 ccTint;
    vec4 postParams;
    vec4 inkHighlightDir[5];
    vec4 inkHighlightColor[5];
    vec4 charaSkyColor;
    vec4 charaGroundColor;
    vec4 charaHemiDir;
    vec4 debugParams;

    vec4 sunSpecular;
    vec4 sunBackside;
    vec4 ambientColor;
    vec4 shadowLightDir;
    vec4 fogColors[4];
    vec4 fogRanges[4];
    vec4 fogDirs[4];
    vec4 lightScales;
    vec4 lmapStage;
    vec4 lmapStageMip1;
    vec4 lmapChara;
    vec4 lmapCharaMip1;
    vec4 rimStage;
    vec4 rimChara;
    vec4 rimStageLight;
    vec4 rimCharaLight;
    vec4 rimStageColor;
    vec4 rimCharaColor;
    mat4 projShadowMtx[2];
    vec4 projShadowUvA[2];
    vec4 projShadowUvB[2];
    vec4 projShadowBright[2];
    vec4 sealDir;
    vec4 sealParams;
    vec4 sealColor;
    vec4 ccHue;
    vec4 ccOffset1;
    vec4 ccOffset2;
    vec4 ccLevel2;
    vec4 ccMul;
    vec4 envParams;
};

uniform sampler2D uScene;
uniform sampler2D uBloom;
uniform sampler2D uDof;
uniform sampler2D uDepth;
uniform sampler2D ccCurve;
layout(std140) uniform Params
{
    vec4 uPost;
    float uDofLevel;
};
uniform sampler2D uExposure;

vec3 tonemap(vec3 c)
{
    c = max(c, vec3(0.0));
    vec3 g = (c * (6.2 * c + 0.5)) / (c * (6.2 * c + 1.7) + 0.06);
    return pow(g, vec3(2.2));
}

const vec3 CC_LUMA = vec3(0.299, 0.587, 0.114);

vec3 hue_rotate(vec3 c, float deg)
{
    if (deg == 0.0)
        return c;
    float a = radians(deg);
    vec3 k = vec3(0.57735027);
    float ca = cos(a);
    return c * ca + cross(k, c) * sin(a) + k * dot(k, c) * (1.0 - ca);
}

vec3 color_correct(vec3 linearColor)
{
    if (ccParams.w == 0.0)
        return linearColor;
    vec3 c = pow(max(linearColor, vec3(0.0)), vec3(1.0 / 2.2));
    c = hue_rotate(c, ccHue.x);
    c = mix(vec3(dot(c, CC_LUMA)), c, ccParams.x);
    c *= ccParams.y;
    if (ccMul.w != 0.0)
    {
        c = c * ccTint.rgb + ccOffset1.rgb;
        c = mix(vec3(dot(c, CC_LUMA)), c, ccOffset1.w);
        c = c * ccLevel2.rgb + ccOffset2.rgb;
        c = mix(vec3(dot(c, CC_LUMA)), c, ccLevel2.w);
        c *= ccMul.rgb * ccOffset2.w;
    }
    c = (c - 0.5) * ccTint.a + 0.5;
    if (postParams.y != 0.0)
    {
        vec3 lc = clamp(c, 0.0, 1.0) * (255.0 / 256.0) + 0.5 / 256.0;
        c = vec3(texture(ccCurve, vec2(lc.r, 0.5)).r, texture(ccCurve, vec2(lc.g, 0.5)).g, texture(ccCurve, vec2(lc.b, 0.5)).b);
    }
    c = pow(max(c, vec3(0.0)), vec3(1.0 / max(ccParams.z, 1e-3)));
    return pow(clamp(c, 0.0, 1.0), vec3(2.2));
}

void main()
{
    vec3 c = texture(uScene, vUV).rgb;
    if (debugParams.x != 0.0)
    {
        FragColor = vec4(c, 1.0);
        return;
    }
    if (uPost.y != 0.0)
    {
        float d = texture(uDepth, vUV).r;
        float dist = d >= 1.0 ? 1e9 : proj[3][2] / ((d * 2.0 - 1.0) + proj[2][2]);
        float coc = clamp(smoothstep(uPost.z, uPost.w, dist) * uDofLevel, 0.0, 1.0);
        c = mix(c, texture(uDof, vUV).rgb, coc);
    }
    c *= texelFetch(uExposure, ivec2(0), 0).r;
    if (uPost.x > 0.0)
        c += texture(uBloom, vUV).rgb * uPost.x;
    FragColor = vec4(color_correct(tonemap(c)), 1.0);
}