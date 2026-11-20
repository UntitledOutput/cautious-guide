#version 450 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUV;

layout(std140) uniform Camera { mat4 view; mat4 proj; mat4 viewProj; vec4 camPos; };

struct Particle { vec4 positionLife; vec4 velocitySize; vec4 color; };
layout(std430) readonly buffer Instances { Particle particles[]; };

out vec2 vUV;
out vec4 vColor;
out vec3 vNormal;
out vec3 vWorldPos;

const float kStretch = 0.05;

mat3 basisFromDir(vec3 f)
{
    vec3 up = abs(f.y) < 0.99 ? vec3(0, 1, 0) : vec3(1, 0, 0);
    vec3 r = normalize(cross(up, f));
    vec3 u = cross(f, r);
    return mat3(r, u, f);
}

void main()
{
    Particle p = particles[gl_InstanceID];
    vUV = aUV;
    vColor = p.color;

    float life = p.positionLife.w;
    if (life <= 0.0) { gl_Position = vec4(0, 0, 2, 1); return; }

    vec3 vel = p.velocitySize.xyz;
    float speed = length(vel);
    vec3 dir = speed > 1e-4 ? vel / speed : vec3(0, 0, 1);
    mat3 R = basisFromDir(dir);

    
    float size = p.velocitySize.w * clamp(life * 4.0, 0.0, 1.0);
    vec3 scale = vec3(size, size, size * (1.0 + speed * kStretch));

    vec3 world = p.positionLife.xyz + R * (aPos * scale);
    vWorldPos = world;
    vNormal = normalize(R * (aNormal / scale)); 
    gl_Position = viewProj * vec4(world, 1.0);
}