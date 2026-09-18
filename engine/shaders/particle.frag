#version 450 core
in vec2 vUV;
in vec4 vColor;
in vec3 vNormal;
out vec4 FragColor;

layout(std140) uniform Material { vec4 look; vec4 shapeParams; };
uniform texture2D particleTex;
uniform sampler sClamp;

float edge(float d, float soft)
{
    float w = max(fwidth(d), 1e-4) + soft;
    return 1.0 - smoothstep(-w, 0.0, d);
}

float triangle(vec2 p, float r)
{
    const float k = 1.7320508;
    p.x = abs(p.x) - r;
    p.y = p.y + r / k;
    if (p.x + k * p.y > 0.0)
        p = vec2(p.x - k * p.y, -k * p.x - p.y) * 0.5;
    p.x -= clamp(p.x, -2.0 * r, 0.0);
    return -length(p) * sign(p.y);
}

void main()
{
    bool configured = shapeParams.w > 0.5;
    int sprite = configured ? int(look.y + 0.5) : 0;
    bool unlit = configured && look.z > 0.5;
    int facing = configured ? int(look.x + 0.5) : 0;
    float intensity = configured ? look.w : 1.0;
    float soft = configured ? shapeParams.y : 0.1;

    vec2 q = vUV * 2.0 - 1.0;
    float r = length(q);
    vec4 tex = vec4(1.0);
    float mask;

    if (sprite == 0)
    {
        float a = vColor.a * smoothstep(1.0, 0.6, r);
        if (a < 0.01) discard;
        float l = unlit ? 1.0 : min(max(dot(vNormal, vec3(1, 1, 1)), 0.0), 1.0) * 0.5 + 0.5;
        FragColor = vec4(l * vColor.rgb * intensity, 1.0);
        return;
    }
    else if (sprite == 1)
        mask = edge(r - 1.0, soft);
    else if (sprite == 2)
        mask = pow(clamp(1.0 - r, 0.0, 1.0), 1.0 + soft * 4.0);
    else if (sprite == 3)
        mask = edge(max(abs(q.x), abs(q.y)) - 1.0, soft);
    else if (sprite == 4)
        mask = edge(triangle(vec2(q.x, q.y + 0.27), 0.95), soft);
    else
    {
        tex = texture(sampler2D(particleTex, sClamp), vUV);
        mask = tex.a;
    }

    float a = vColor.a * mask;
    if (a < 0.003) discard;

    float l = 1.0;
    if (!unlit)
    {
        vec3 n = facing == 0 ? normalize(vNormal) : normalize(vec3(q, sqrt(max(1.0 - r * r, 0.0))));
        vec3 L = facing == 0 ? vec3(0.577) : normalize(vec3(-0.4, 0.6, 0.7));
        l = clamp(dot(n, L), 0.0, 1.0) * 0.5 + 0.5;
    }
    FragColor = vec4(vColor.rgb * tex.rgb * l * intensity, a);
}
