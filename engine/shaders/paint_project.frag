#version 440 core
in vec2 vPaintUV;
out vec4 FragColor;

uniform texture2D paintMap;
uniform sampler sRepeat;

vec2 sample_paint(texture2D tex, vec2 uv)
{
    ivec2 size = textureSize(sampler2D(tex, sRepeat), 0);
    vec2 p = uv * vec2(size) - 0.5;
    ivec2 i0 = ivec2(floor(p));
    vec2 f = fract(p);

    float weights[4] = float[4]((1.0 - f.x) * (1.0 - f.y), f.x * (1.0 - f.y), (1.0 - f.x) * f.y, f.x * f.y);
    ivec2 offsets[4] = ivec2[4](ivec2(0, 0), ivec2(1, 0), ivec2(0, 1), ivec2(1, 1));

    float teamCoverage[4] = float[4](0.0, 0.0, 0.0, 0.0);
    for (int i = 0; i < 4; ++i)
    {
        vec2 t = texelFetch(sampler2D(tex, sRepeat), clamp(i0 + offsets[i], ivec2(0), size - 1), 0).rg;
        teamCoverage[int(t.g * 3.0 + 0.5)] += weights[i] * t.r;
    }

    int team = 0;
    for (int i = 1; i < 4; ++i)
        if (teamCoverage[i] > teamCoverage[team])
            team = i;

    return vec2(teamCoverage[0] + teamCoverage[1] + teamCoverage[2] + teamCoverage[3], float(team));
}

void main()
{
    vec2 p = sample_paint(paintMap, vPaintUV);
    int team = int(p.y + 0.5);
    FragColor = vec4(team == 0 ? p.x : 0.0, team == 1 ? p.x : 0.0, 0.0, 1.0);
}
