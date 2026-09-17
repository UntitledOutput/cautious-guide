#version 450 core

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 3) in uvec4 aJoints;
layout(location = 4) in vec4 aWeights;
layout(location = 6) in vec2 aUV2;

layout(std140) uniform Object
{
    mat4 model;
    uvec4 skin;
};

layout(std430, binding = 3) readonly buffer Joints
{
    mat4 joints[];
};

out vec3 vPosition;
out vec3 vNormal;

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
    vPosition = (m * vec4(aPosition, 1.0)).xyz;
    vNormal = mat3(m) * aNormal;
    gl_Position = vec4(aUV2 * 2.0 - 1.0, 0.0, 1.0);
}
