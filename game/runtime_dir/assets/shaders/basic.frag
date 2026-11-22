#version 440 core
in vec3 vNormal;
in vec3 vWorldPos;
in vec2 vUV;
in vec2 vUV1;
out vec4 FragColor;

layout(std140) uniform Camera
{
    mat4 view;
    mat4 proj;
    mat4 viewProj;
    vec4 camPos;
};

// names match the Gambit_UBER material params / shader options, so the resolver can copy them straight from the bfres
layout(std140) uniform Material
{
    vec4 paintColor0;
    vec4 paintColor1;
    vec4 paintColor2;
    vec4 paintColor3;

    vec3 albedo_tex_color;  float transparency;
    vec3 specular_color;    float specular_intensity;
    vec3 emission_color;    float emission_intensity;
    vec3 edge_light_color;  float edge_light_intensity;
    vec3 transmit_color;    float transmit_intensity;
    vec3 team_color;        float specular_roughness;

    float specular_fresnel_i;
    float normal_map_weight;
    float edge_light_sharpness;
    float edge_light_rim_i;
    float transmit_edge_intensity;
    float transmit_edge_power;
    float albedo_emission_power;
    float light_fresnel_power;

    int usePaintMap;
    int enable_normal_map;
    int enable_specular;
    int enable_specular_mask;
    int enable_edge_light;
    int enable_emission;
    int enable_emission_map;
    int enable_opa_trans;
    int enable_opa_trans_tex;
    int enable_multi_texture;
    int multi_tex_calc_type_color;
    int enable_fog;
    int gambit_enable_team_color;
    int gambit_enable_albedo_emission;
    int gambit_enable_light_fresnel;
    int tex_idx_transmit;
    int tex_idx_team;
    int tex_idx_emission;
    int tex_idx_multi_a;
    int alpha_test;
    int enable_color_buffer;
    int enable_bake_texture;
    int bake_shadow_type;
    int bake_light_type;

    vec4 gsys_bake_st0;            // shadow/ao atlas rect, already baked into uv1 by the loader
    vec4 gsys_bake_st1;            // light atlas
    vec3 gsys_bake_light_scale;    float gsys_bake_opacity;
    float ao_density;
    float shadow_density;
    int unlit;
    int color_buffer_as_albedo;
    int gambit_paintable;
    float refraction_intensity;
};

layout(std140) uniform Scene
{
    vec4 sunDirection;
    vec4 sunColor;
    vec4 skyColor;
    vec4 groundColor;
    vec4 fogColor;
    vec4 fogParams;
};

// shader-side sampler names from the bfsha; _g0.._g4 are general slots picked by the tex_idx_* options
uniform sampler2D _a0;
uniform sampler2D _n0;
uniform sampler2D _s0;
uniform sampler2D _e0; // gltf emissive
uniform sampler2D _b0; // baked shadow/ao, the baked light goes through _g0
uniform sampler2D _g0;
uniform sampler2D _g1;
uniform sampler2D _g2;
uniform sampler2D _g3;
uniform sampler2D _g4;
uniform sampler2D paintMap;
uniform sampler2D colorBuffer;
uniform samplerCube envCube;
uniform samplerCube envCubeInk; // copy of the scene behind, for glass

const float EXPOSURE = 1.0;
const float NORMAL_Y_SIGN = 1.0; // flip to -1 if bumps look inverted
const float TRANSMIT_SCALE = 0.3;
const float ALPHA_CUTOFF = 0.5;
const float INK_THRESHOLD = 0.5;
const float REFRACTION_STRENGTH = 0.03;
const float BAKE_INDIRECT_SCALE = 0.25; // set to 0 to compare against switch toolbox, which skips the light bake
const float PI = 3.14159265;

vec2 sample_paint(sampler2D tex, vec2 uv)
{
    ivec2 size = textureSize(tex, 0);
    vec2 p = uv * vec2(size) - 0.5;
    ivec2 i0 = ivec2(floor(p));
    vec2 f = fract(p);

    float weights[4] = float[4]((1.0 - f.x) * (1.0 - f.y), f.x * (1.0 - f.y), (1.0 - f.x) * f.y, f.x * f.y);
    ivec2 offsets[4] = ivec2[4](ivec2(0, 0), ivec2(1, 0), ivec2(0, 1), ivec2(1, 1));

    float teamCoverage[4] = float[4](0.0, 0.0, 0.0, 0.0);
    for (int i = 0; i < 4; ++i)
    {
        vec2 t = texelFetch(tex, clamp(i0 + offsets[i], ivec2(0), size - 1), 0).rg;
        teamCoverage[int(t.g * 3.0 + 0.5)] += weights[i] * t.r;
    }

    int team = 0;
    for (int i = 1; i < 4; ++i)
        if (teamCoverage[i] > teamCoverage[team])
            team = i;

    return vec2(teamCoverage[team], float(team));
}

vec4 sample_g(int idx, vec2 uv)
{
    switch (idx)
    {
        case 0: return texture(_g0, uv);
        case 1: return texture(_g1, uv);
        case 2: return texture(_g2, uv);
        case 3: return texture(_g3, uv);
        case 4: return texture(_g4, uv);
    }
    return vec4(1.0);
}

// tangent frame from screen derivatives, the engine vertex has no tangents
mat3 cotangent_frame(vec3 N, vec3 p, vec2 uv)
{
    vec3 dp1 = dFdx(p), dp2 = dFdy(p);
    vec2 duv1 = dFdx(uv), duv2 = dFdy(uv);
    vec3 dp2perp = cross(dp2, N);
    vec3 dp1perp = cross(N, dp1);
    vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float invmax = inversesqrt(max(max(dot(T, T), dot(B, B)), 1e-12));
    return mat3(T * invmax, B * invmax, N);
}

float ink_height(vec2 uv)
{
    return smoothstep(INK_THRESHOLD - 0.2, INK_THRESHOLD + 0.2, sample_paint(paintMap, uv).x);
}

// bumps the ink edges up so splats read as a raised layer
vec3 ink_normal(vec3 N, vec3 p, vec2 uv)
{
    vec2 dx = dFdx(uv), dy = dFdy(uv);
    float h = ink_height(uv);
    float dBs = ink_height(uv + dx) - h;
    float dBt = ink_height(uv + dy) - h;

    vec3 dpdx = dFdx(p), dpdy = dFdy(p);
    vec3 r1 = cross(dpdy, N);
    vec3 r2 = cross(N, dpdx);
    float det = dot(dpdx, r1);
    vec3 grad = sign(det) * (dBs * r1 + dBt * r2);
    return normalize(abs(det) * N - 4.0 * grad);
}

float D_GGX(float NdotH, float a)
{
    float a2 = a * a;
    float d = NdotH * NdotH * (a2 - 1.0) + 1.0;
    return a2 / (PI * d * d);
}

float vis_smith(float NdotV, float NdotL, float a)
{
    float k = a * 0.5;
    float gv = NdotV / (NdotV * (1.0 - k) + k);
    float gl = NdotL / (NdotL * (1.0 - k) + k);
    return gv * gl / max(4.0 * NdotV * NdotL, 1e-4);
}

// keeps midtones as-is and rolls off highlights
vec3 tonemap(vec3 c)
{
    c *= EXPOSURE;
    float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
    float k = l - 0.6;
    float lm = l < 0.6 ? l : 0.6 + k / (1.0 + k / 0.4);
    return clamp(c * (lm / max(l, 1e-4)), 0.0, 1.0);
}

void main()
{

    vec4 albedo = texture(_a0, vUV);
    if (alpha_test != 0 && albedo.a < ALPHA_CUTOFF)
        discard;
    albedo.a *= transparency;

    // the multi texture acts as the mask for where albedo_tex_color (the tentacle/team tint) goes
    if (enable_multi_texture != 0 && tex_idx_multi_a >= 0 && multi_tex_calc_type_color == 1)
        albedo.rgb = mix(albedo.rgb, albedo.rgb * albedo_tex_color, sample_g(tex_idx_multi_a, vUV).r);
    else
        albedo.rgb *= albedo_tex_color;

    if (gambit_enable_team_color != 0 && tex_idx_team >= 0)
        albedo.rgb = mix(albedo.rgb, team_color, sample_g(tex_idx_team, vUV).r);

    if (unlit != 0)
    {
        FragColor = vec4(albedo.rgb, albedo.a);
        return;
    }

    if (enable_color_buffer != 0)
    {
        albedo.rgb = mix(albedo.rgb, albedo.rgb * albedo_tex_color, sample_g(tex_idx_multi_a, vUV).r);
    }

    vec3 Ngeo = normalize(vNormal);
    vec3 N = Ngeo;
    if (enable_normal_map != 0)
    {
        vec2 nxy = texture(_n0, vUV).rg * 2.0 - 1.0;
        nxy.y *= NORMAL_Y_SIGN;
        nxy *= normal_map_weight;
        vec3 nt = vec3(nxy, sqrt(clamp(1.0 - dot(nxy, nxy), 0.0, 1.0)));
        N = normalize(cotangent_frame(Ngeo, vWorldPos, vUV) * nt);
    }

    float specMask = enable_specular_mask != 0 ? texture(_s0, vUV).r : 1.0;
    vec3 specColor = enable_specular != 0 ? specular_color * specular_intensity * specMask : vec3(0.0);
    float roughness = clamp(specular_roughness, 0.04, 1.0);
    float f0 = mix(0.5, 0.04, clamp(specular_fresnel_i, 0.0, 1.0));
    bool glass = enable_color_buffer != 0 && color_buffer_as_albedo != 0;
    if (glass)
        f0 = 0.04;

    vec3 emission = vec3(0.0);
    if (enable_emission != 0)
    {
        emission = emission_color * emission_intensity;
        if (enable_emission_map != 0)
            emission *= tex_idx_emission >= 0 ? sample_g(tex_idx_emission, vUV).rgb : texture(_e0, vUV).rgb;
        if (gambit_enable_albedo_emission != 0)
            emission *= pow(albedo.rgb, vec3(albedo_emission_power));
    }

    float ink = 0.0;
    if (usePaintMap != 0 && gambit_paintable != 0)
    {
        vec2 p = sample_paint(paintMap, vUV1);
        float w = fwidth(p.x);
        ink = smoothstep(INK_THRESHOLD - w, INK_THRESHOLD + w, p.x);

        vec4 colors[4] = vec4[4](paintColor0, paintColor1, paintColor2, paintColor3);
        vec3 inkColor = colors[int(p.y)].rgb;

        N = normalize(mix(N, ink_normal(Ngeo, vWorldPos, vUV1), ink));
        albedo.rgb = mix(albedo.rgb, inkColor, ink);
        specColor = mix(specColor, vec3(1.0), ink);
        roughness = mix(roughness, 0.12, ink);
        f0 = mix(f0, 0.06, ink);
        emission += inkColor * 0.06 * ink;
    }

    vec3 V = normalize(camPos.xyz - vWorldPos);
    vec3 L = normalize(sunDirection.xyz);
    vec3 H = normalize(V + L);
    float NdotL = dot(N, L);
    float NdotLc = max(NdotL, 0.0);
    float NdotV = max(dot(N, V), 1e-4);
    float NdotH = max(dot(N, H), 0.0);
    float VdotH = max(dot(V, H), 0.0);
    float hemi = N.y * 0.5 + 0.5;

    // baked lighting for the map. the loader already applies gsys_bake_st0 to uv1 (the paint map relies on that),
    // so vUV1 is in shadow-atlas space and the light atlas uv is rebuilt from it
    float bakeShadow = 1.0;
    float bakeAO = 1.0;
    vec3 bakeLight = vec3(0.0);
    if (enable_bake_texture != 0)
    {
        if (bake_shadow_type >= 0)
        {
            // type 0 = ao in r, 1 = shadow in r, 2 = ao in r + shadow in g
            vec2 sa = texture(_b0, vUV1).rg;
            float ao = bake_shadow_type == 1 ? 1.0 : sa.r;
            float sh = bake_shadow_type == 1 ? sa.r : (bake_shadow_type == 2 ? sa.g : 1.0);
            bakeAO = 1.0 - (1.0 - ao) * ao_density * gsys_bake_opacity;
            bakeShadow = 1.0 - (1.0 - sh) * shadow_density * gsys_bake_opacity;
        }
        if (bake_light_type == 0)
        {
            vec2 rawUV = (vUV1 - gsys_bake_st0.zw) / max(abs(gsys_bake_st0.xy), vec2(1e-6)) * sign(gsys_bake_st0.xy);
            vec4 bl = texture(_g0, rawUV * gsys_bake_st1.xy + gsys_bake_st1.zw);
            bakeLight = bl.rgb * bl.a * gsys_bake_light_scale * BAKE_INDIRECT_SCALE;
        }
    }

    // slightly wrapped diffuse for the soft, bright look
    float diff = clamp((NdotL + 0.25) / 1.25, 0.0, 1.0) * bakeShadow;
    vec3 ambient = mix(groundColor.rgb, skyColor.rgb, hemi) * bakeAO + bakeLight;

    float a = roughness * roughness;
    float F = f0 + (1.0 - f0) * pow(1.0 - VdotH, 5.0);
    vec3 spec = PI * D_GGX(NdotH, a) * vis_smith(NdotV, NdotLc, a) * F * specColor * NdotLc * bakeShadow;

    vec3 R = reflect(-V, N);
    vec3 env = mix(groundColor.rgb, skyColor.rgb * 1.4, smoothstep(-0.2, 0.4, R.y));
    int envLevels = textureQueryLevels(envCube);
    if (envLevels > 1)
    {
        float lod = roughness * float(envLevels - 1);
        env = textureLod(envCube, R, lod).rgb;
        if (ink > 0.0 && textureQueryLevels(envCubeInk) > 1)
            env = mix(env, textureLod(envCubeInk, R, lod).rgb, ink);
    }
    float Fa = f0 + (max(1.0 - roughness, f0) - f0) * pow(1.0 - NdotV, 5.0);
    vec3 envSpec = env * Fa * specColor * (1.0 - roughness * 0.7) * bakeAO;

    vec3 lightFres = vec3(0.0);
    if (gambit_enable_light_fresnel != 0 && !glass)
        lightFres = albedo.rgb * sunColor.rgb * pow(1.0 - NdotV, light_fresnel_power) * clamp(NdotL + 0.5, 0.0, 1.0) * 0.35;

    vec3 edge = vec3(0.0);
    if (enable_edge_light != 0)
        edge = edge_light_color * edge_light_intensity * edge_light_rim_i
             * pow(1.0 - NdotV, 1.0 / max(edge_light_sharpness, 0.05)) * mix(0.5, 1.0, hemi);

    vec3 transmit = vec3(0.0);
    if (enable_opa_trans != 0)
    {
        float t = (enable_opa_trans_tex != 0 && tex_idx_transmit >= 0) ? sample_g(tex_idx_transmit, vUV).r : 1.0;
        float back = pow(clamp(dot(V, -L), 0.0, 1.0), 4.0);
        float rim = pow(1.0 - NdotV, transmit_edge_power) * transmit_edge_intensity * (1.0 - 0.5 * NdotLc);
        transmit = transmit_color * transmit_intensity * t * (back + rim) * TRANSMIT_SCALE;
    }

    vec3 diffuseLit = albedo.rgb * (ambient + sunColor.rgb * diff);

    // glass: see the scene behind through the tint, bent a little by the normal map
    if (enable_color_buffer != 0)
    {
        mat3 v = mat3(view);
        float strength = refraction_intensity > 0.0 ? refraction_intensity : REFRACTION_STRENGTH;
        vec2 offset = ((v * N).xy - (v * Ngeo).xy) * strength;
        vec2 screenUV = gl_FragCoord.xy / vec2(textureSize(colorBuffer, 0));
        vec3 behind = texture(colorBuffer, screenUV + offset).rgb;
        if (color_buffer_as_albedo != 0)
            diffuseLit = behind * albedo_tex_color;
        else
            diffuseLit = mix(behind * albedo.rgb, diffuseLit, clamp(transparency, 0.0, 1.0));
    }

    vec3 color = diffuseLit
               + spec * sunColor.rgb
               + envSpec
               + lightFres
               + edge
               + transmit
               + emission;

    if (enable_fog != 0 && !glass)
    {
        float d = length(camPos.xyz - vWorldPos);
        color = mix(color, fogColor.rgb, smoothstep(fogParams.x, fogParams.y, d) * fogColor.a);
    }

    // framebuffer is GL_FRAMEBUFFER_SRGB, so output stays linear
    FragColor = vec4(tonemap(color), albedo.a);
}