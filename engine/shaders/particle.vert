#version 450 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUV;

layout(std140) uniform Camera { mat4 view; mat4 proj; mat4 viewProj; vec4 camPos; };
layout(std140) uniform Material { vec4 look; vec4 shapeParams; };

struct Particle { vec4 positionLife; vec4 velocitySize; vec4 color; vec4 extra; };
layout(std430) readonly buffer Instances { Particle particles[]; };

out vec2 vUV;
out vec4 vColor;
out vec3 vNormal;
out vec3 vWorldPos;

mat3 basisFromDir(vec3 f)
{
    vec3 up = abs(f.y) < 0.99 ? vec3(0, 1, 0) : vec3(1, 0, 0);
    vec3 r = normalize(cross(up, f));
    vec3 u = cross(f, r);
    return mat3(r, u, f);
}

vec2 rotate2(vec2 v, float a)
{
    float c = cos(a), s = sin(a);
    return vec2(c * v.x - s * v.y, s * v.x + c * v.y);
}

void main()
{
    Particle p = particles[gl_InstanceIndex];
    vUV = aUV;
    vColor = p.color;

    float life = p.positionLife.w;
    if (life <= 0.0) { gl_Position = vec4(0, 0, 2, 1); return; }

    bool configured = shapeParams.w > 0.5;
    float stretch = configured ? shapeParams.x : 0.05;
    int facing = configured ? int(look.x + 0.5) : 0;
    float angle = p.extra.x;

    vec3 vel = p.velocitySize.xyz;
    float speed = length(vel);
    float size = p.velocitySize.w * clamp(life * 4.0, 0.0, 1.0);

    if (facing == 0)
    {
        vec3 dir = speed > 1e-4 ? vel / speed : vec3(0, 0, 1);
        mat3 R = basisFromDir(dir);
        vec3 local = vec3(rotate2(aPos.xy, angle), aPos.z);
        vec3 n = vec3(rotate2(aNormal.xy, angle), aNormal.z);
        vec3 scale = vec3(size, size, size * (1.0 + speed * stretch));
        vec3 world = p.positionLife.xyz + R * (local * scale);
        vWorldPos = world;
        vNormal = normalize(R * (n / scale));
        gl_Position = viewProj * vec4(world, 1.0);
        return;
    }

    vec4 center = view * vec4(p.positionLife.xyz, 1.0);
    vec2 corner = aPos.xy * size;
    if (facing == 2 && speed > 1e-4)
    {
        vec2 sv = (view * vec4(vel, 0.0)).xy;
        float sl = length(sv);
        vec2 ax = sl > 1e-4 ? sv / sl : vec2(1, 0);
        vec2 ay = vec2(-ax.y, ax.x);
        corner = rotate2(corner, angle);
        corner = ax * corner.x * (1.0 + sl * stretch) + ay * corner.y;
    }
    else
        corner = rotate2(corner, angle);

    vec4 viewPos = center + vec4(corner, 0.0, 0.0);
    vWorldPos = p.positionLife.xyz;
    vNormal = vec3(0, 0, 1);
    gl_Position = proj * viewPos;
}
