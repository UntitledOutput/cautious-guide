#version 440 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;
layout (location = 3) in uvec4 aJoints;
layout (location = 4) in vec4 aWeights;
layout (location = 5) in vec2 aUV1;
layout (location = 6) in vec2 aUV2;
layout (location = 7) in vec2 aUV3;
layout (location = 8) in vec4 aColor;

layout(std140) uniform Camera
{
    mat4 view;
    mat4 proj;
    mat4 viewProj;
    vec4 camPos;
};

layout(std140) uniform Object
{
    mat4 model;
    uvec4 skin;
};

layout(std430) readonly buffer Joints
{
    mat4 joints[];
};

out vec3 vNormal;
out vec3 vWorldPos;
out vec2 vUV;
out vec2 vUV1;
out vec2 vPaintUV;
out vec2 vDetailUV;
out vec4 vColor;

void main()
{
    mat4 m = model;
    if (skin.y > 0u)
    {
        m *= aWeights.x * joints[skin.x + aJoints.x]
           + aWeights.y * joints[skin.x + aJoints.y]
           + aWeights.z * joints[skin.x + aJoints.z]
           + aWeights.w * joints[skin.x + aJoints.w];
    }

    vec4 wp = m * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    vNormal = mat3(m) * aNormal;
    vUV = aUV;
    vUV1 = aUV1;
    vPaintUV = aUV2;
    vDetailUV = aUV3;
    vColor = aColor;
    gl_Position = viewProj * wp;
}
