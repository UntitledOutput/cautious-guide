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
};

uniform sampler2D uScene;
uniform sampler2D uBloom;
uniform sampler2D uDof;
uniform sampler2D uDepth;
uniform vec4 uPost;
uniform float uDofLevel;

const float EXPOSURE = 1.0;

vec3 tonemap(vec3 c)
{
    c *= EXPOSURE;
    float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
    float k = l - 0.6;
    float lm = l < 0.6 ? l : 0.6 + k / (1.0 + k / 0.4);
    return clamp(c * (lm / max(l, 1e-4)), 0.0, 1.0);
}

vec3 color_correct(vec3 linearColor)
{
    if (ccParams.w == 0.0)
        return linearColor;
    vec3 c = pow(max(linearColor, vec3(0.0)), vec3(1.0 / 2.2));
    float l = dot(c, vec3(0.299, 0.587, 0.114));
    c = mix(vec3(l), c, ccParams.x);
    c *= ccParams.y * ccTint.rgb;
    c = (c - 0.5) * ccTint.a + 0.5;
    c = pow(max(c, vec3(0.0)), vec3(1.0 / max(ccParams.z, 1e-3)));
    return pow(clamp(c, 0.0, 1.0), vec3(2.2));
}

void main()
{
    vec3 c = texture(uScene, vUV).rgb;
    if (uPost.y != 0.0)
    {
        float d = texture(uDepth, vUV).r;
        float dist = d >= 1.0 ? 1e9 : proj[3][2] / ((d * 2.0 - 1.0) + proj[2][2]);
        float coc = clamp(smoothstep(uPost.z, uPost.w, dist) * uDofLevel, 0.0, 1.0);
        c = mix(c, texture(uDof, vUV).rgb, coc);
    }
    if (uPost.x > 0.0)
        c += texture(uBloom, vUV).rgb * uPost.x;
    FragColor = vec4(color_correct(tonemap(c)), 1.0);
}