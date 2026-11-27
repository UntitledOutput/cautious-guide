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

    vec4 gsys_bake_st0;
    vec4 gsys_bake_st1;
    vec3 gsys_bake_light_scale;    float gsys_bake_opacity;
    float ao_density;
    float shadow_density;
    int unlit;
    int color_buffer_as_albedo;
    int gambit_paintable;
    int gambit_wall_paintable;
    int use_chara_ambient;
    float refraction_intensity;

    int gambit_enable_team_color_transmit;
    int gambit_enable_conservation_spec_energy;
    int gambit_paint_indirect_illumination;
    int enable_opa_trans_edge_eff;
    int enable_dynamic_depth_shadow;
    int multi_tex_calc_type_alpha;
    float transmit_shadow_intensity;
    float paint_indirect_illumination_eff;
    vec4 multi_tex_reg0;
    vec4 multi_tex_reg1;
    vec4 multi_tex_reg2;
    vec4 tex_mtx0_r0;
    vec4 tex_mtx0_r1;
    vec4 paint_indirect_color;
    float team_color_offset_hue;
    float team_color_offset_saturation;
    float team_color_offset_brightness;
    int use_eye_color;
    vec4 eye_color;
    vec3 two_color_complement_color;
    float two_color_complement_paint_intensity;
    int enable_specular_mask_rougness;
    int enable_roughness_specular_mask_inv;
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

uniform texture2D _a0;
uniform texture2D _n0;
uniform texture2D _s0;
uniform texture2D _e0;
uniform texture2D _b0;
uniform texture2D _g0;
uniform texture2D _g1;
uniform texture2D _g2;
uniform texture2D _g3;
uniform texture2D _g4;
uniform texture2D _stain;
uniform texture2D paintMap;
uniform texture2D colorBuffer;
uniform textureCube envCube;
uniform textureCube envCubeInk;
uniform texture2D shadowMap;
uniform texture2D cloudMap;
uniform texture2D ccCurve;
uniform texture2D lmapLut;
uniform sampler sRepeat;
uniform sampler sClamp;
uniform sampler sCube;
uniform sampler sShadow;

const float EXPOSURE = 1.0;
const float NORMAL_Y_SIGN = -1.0;
const float TRANSMIT_SCALE = 0.3;
const float ALPHA_CUTOFF = 0.5;
const float INK_THRESHOLD = 0.5;
const float INK_BUMP = 0.6;
const float REFRACTION_STRENGTH = 0.03;
const float BAKE_INDIRECT_SCALE = 1.0;
const float PI = 3.14159265;
const float CHARA_INK_ROUGHNESS = 0.025;
const float CHARA_INK_FLATTEN = 0.858;
const vec3 CHARA_AO_COLOR = vec3(0.1725, 0.1765, 0.251);
const float CHARA_MIN_ROUGHNESS = 0.1;
const float CHARA_INK_GLOW = 0.25;
const float CHARA_INK_FRESNEL_SCALE = 0.02;
const float CHARA_INK_FRESNEL_POWER = 0.2;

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

    return vec2(teamCoverage[team], float(team));
}

float sample_shadow(vec3 wp, float NdotL)
{
    if (shadowParams.x == 0.0)
        return 1.0;
    vec4 c = shadowViewProj * vec4(wp, 1.0);
    vec3 p = c.xyz / c.w * 0.5 + 0.5;
    if (p.x <= 0.0 || p.x >= 1.0 || p.y <= 0.0 || p.y >= 1.0 || p.z >= 1.0)
        return 1.0;
    float bias = shadowParams.y * (1.0 + 2.0 * (1.0 - clamp(NdotL, 0.0, 1.0)));
    float lit = 0.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
            lit += p.z - bias > texture(sampler2D(shadowMap, sShadow), p.xy + vec2(x, y) * shadowParams.z).r ? 0.0 : 1.0;
    float edgeDist = min(min(p.x, 1.0 - p.x), min(p.y, 1.0 - p.y));
    return mix(1.0, mix(1.0, lit / 9.0, shadowParams.w), smoothstep(0.0, 0.1, edgeDist));
}

float proj_shadow(int i, vec3 wp)
{
    if (projShadowBright[i].w == 0.0)
        return 1.0;
    vec4 c = projShadowMtx[i] * vec4(wp, 1.0);
    if (c.w <= 0.0)
        return 1.0;
    vec3 p = vec3(c.xy / c.w * 0.5 + 0.5, 1.0);
    vec2 uv = vec2(dot(projShadowUvA[i].xyz, p), dot(projShadowUvB[i].xyz, p));
    if (projShadowUvB[i].w == 0.0 && (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))))
        return 1.0;
    return mix(1.0, texture(sampler2D(cloudMap, sRepeat), uv).r, projShadowUvA[i].w);
}

float cloud_shadow(vec3 wp)
{
    if (cloudParams.z == 0.0)
        return 1.0;
    return proj_shadow(0, wp) * proj_shadow(1, wp);
}

vec3 proj_bright()
{
    vec3 b = vec3(1.0);
    for (int i = 0; i < 2; ++i)
        if (projShadowBright[i].w != 0.0)
            b *= projShadowBright[i].rgb;
    return b;
}

vec3 blob_shadow(vec3 wp)
{
    if (blobParams.z == 0.0)
        return vec3(1.0);
    vec3 center = blobShadow.xyz;
    if (sealDir.w != 0.0)
        center.y = 0.0;
    vec3 d = wp - center;
    vec3 ld = normalize(sealDir.xyz);
    if (abs(ld.y) > 1e-3)
        d.xz -= ld.xz / ld.y * d.y;
    float soft = clamp(1.0 - sealParams.x * 0.07, 0.0, 0.95);
    float radial = 1.0 - smoothstep(blobShadow.w * soft, blobShadow.w, length(d.xz));
    float vertical = sealParams.y != 0.0 ? 1.0 - smoothstep(sealParams.z, sealParams.w, abs(d.y))
                                         : 1.0 - smoothstep(0.0, blobParams.y, abs(d.y));
    return mix(vec3(1.0), sealColor.rgb, sealColor.a * radial * vertical);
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
        c = vec3(texture(sampler2D(ccCurve, sRepeat), vec2(lc.r, 0.5)).r, texture(sampler2D(ccCurve, sRepeat), vec2(lc.g, 0.5)).g, texture(sampler2D(ccCurve, sRepeat), vec2(lc.b, 0.5)).b);
    }
    c = pow(max(c, vec3(0.0)), vec3(1.0 / max(ccParams.z, 1e-3)));
    return pow(clamp(c, 0.0, 1.0), vec3(2.2));
}

vec3 ink_highlights(vec3 R, float rough)
{
    float a = rough * rough;
    vec3 sum = vec3(0.0);
    for (int i = 0; i < 5; ++i)
    {
        float intensity = inkHighlightDir[i].w;
        if (intensity <= 0.0)
            continue;
        float r = inkHighlightColor[i].w;
        float w = max(r * r, a * a);
        float lobe = exp((dot(R, inkHighlightDir[i].xyz) - 1.0) / w);
        sum += inkHighlightColor[i].rgb * intensity * (r * r / w) * lobe;
    }
    return sum;
}

vec3 offset_team_color(vec3 c)
{
    if (team_color_offset_hue == 0.0 && team_color_offset_saturation == 0.0 && team_color_offset_brightness == 0.0)
        return c;
    float mx = max(c.r, max(c.g, c.b));
    float mn = min(c.r, min(c.g, c.b));
    float d = mx - mn;
    float h = 0.0;
    if (d > 1e-5)
    {
        if (mx == c.r)
            h = mod((c.g - c.b) / d, 6.0);
        else if (mx == c.g)
            h = (c.b - c.r) / d + 2.0;
        else
            h = (c.r - c.g) / d + 4.0;
    }
    float sat = mx > 1e-5 ? d / mx : 0.0;
    h = mod(h + team_color_offset_hue * 6.0, 6.0);
    sat = clamp(sat + team_color_offset_saturation, 0.0, 1.0);
    float v = max(mx * (1.0 + team_color_offset_brightness), 0.0);
    vec3 k = clamp(abs(mod(h + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
    return v * mix(vec3(1.0), k, sat);
}

vec4 sample_g(int idx, vec2 uv)
{
    switch (idx)
    {
        case 0: return texture(sampler2D(_g0, sRepeat), uv);
        case 1: return texture(sampler2D(_g1, sRepeat), uv);
        case 2: return texture(sampler2D(_g2, sRepeat), uv);
        case 3: return texture(sampler2D(_g3, sRepeat), uv);
        case 4: return texture(sampler2D(_g4, sRepeat), uv);
    }
    return vec4(1.0);
}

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
    return sample_paint(paintMap, uv).x;
}

vec3 ink_normal(vec3 N, vec3 p, vec2 uv)
{
    vec2 texel = 0.8 / vec2(textureSize(sampler2D(paintMap, sRepeat), 0));
    float h = ink_height(uv);
    float dhu = ink_height(uv + vec2(texel.x, 0.0)) - h;
    float dhv = ink_height(uv + vec2(0.0, texel.y)) - h;

    vec3 dp1 = dFdx(p), dp2 = dFdy(p);
    vec2 duv1 = dFdx(uv), duv2 = dFdy(uv);
    vec3 dp2perp = cross(dp2, N);
    vec3 dp1perp = cross(N, dp1);
    vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float lt = dot(T, T), lb = dot(B, B);
    if (lt < 1e-20 || lb < 1e-20)
        return N;
    T *= inversesqrt(lt);
    B *= inversesqrt(lb);

    return normalize(N - INK_BUMP * (dhu * T + dhv * B));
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

vec3 tonemap(vec3 c)
{
    c = max(c * EXPOSURE, vec3(0.0));
    vec3 f = (c * (6.2 * c + 0.5)) / (c * (6.2 * c + 1.7) + 0.06);
    return pow(f, vec3(2.2));
}


const int envFlip = 0;

vec3 env_dir(vec3 r)
{
    if (envFlip == 1) return vec3(r.x, r.y, -r.z);
    if (envFlip == 2) return vec3(-r.x, r.y, r.z);
    if (envFlip == 3) return vec3(r.x, -r.y, r.z);
    if (envFlip == 4) return vec3(-r.x, -r.y, r.z);
    if (envFlip == 5) return vec3(-r.x, r.y, -r.z);
    if (envFlip == 6) return vec3(r.x, -r.y, -r.z);
    if (envFlip == 7) return vec3(-r.x, -r.y, -r.z);
    return r;
}

float sun_lut(float nl, float type, bool chara)
{
    float h = nl * 0.5 + 0.5;
    float x = type > 1.5 ? h : type > 0.5 ? h * h : clamp(nl, 0.0, 1.0);
    return textureLod(sampler2D(lmapLut, sRepeat), vec2((x * 63.0 + 0.5) / 64.0, chara ? 0.75 : 0.25), 0.0).r;
}

vec3 irradiance(vec3 N, vec3 V, vec3 up, vec3 sky, vec3 ground, float shadow, bool chara)
{
    vec4 m0 = chara ? lmapChara : lmapStage;
    vec4 m1 = chara ? lmapCharaMip1 : lmapStageMip1;
    vec3 hemiC = mix(ground, sky, dot(N, up) * 0.5 + 0.5);
    float nl = dot(N, normalize(sunDirection.xyz));
    vec3 sun = (sunColor.rgb * proj_bright() * sun_lut(nl, m0.w, chara) + sunBackside.rgb * clamp(-nl, 0.0, 1.0)) * (1.0 / 3.14159265);    vec3 amb = ambientColor.rgb;
    vec3 lit = hemiC * m0.x + sun * m0.y + amb * m0.z;
    vec3 dark = hemiC * m1.x + sun * m1.y + amb * m1.z;
    vec3 result = mix(lit, dark, shadow);

    vec4 rp = chara ? rimChara : rimStage;
    if (rp.w > 0.0)
    {
        vec3 rl = chara ? rimCharaLight.xyz : rimStageLight.xyz;
        vec3 rc = chara ? rimCharaColor.rgb : rimStageColor.rgb;
        float width = max(rp.x, 1e-3);
        float edge = clamp((1.0 - max(dot(N, V), 0.0) - (1.0 - width)) / width, 0.0, 1.0);
        float facing = clamp((dot(N, rl) + rp.y) / (1.0 + rp.y), 0.0, 1.0);
        result += rc * rp.w * pow(edge, max(rp.z, 0.01)) * facing * (1.0 - shadow);
    }
    return result;
}
const float SNAPSHOT_SCALE = 0.25;

vec3 decode_env(vec4 e, float encoded)
{
    return encoded > 0.5 ? e.rgb * SNAPSHOT_SCALE : e.rgb;
}
void main()
{
    vec2 uv0 = vUV;
    if (tex_mtx0_r0.x != 0.0 || tex_mtx0_r0.y != 0.0)
        uv0 = vec2(dot(tex_mtx0_r0.xyz, vec3(vUV, 1.0)), dot(tex_mtx0_r1.xyz, vec3(vUV, 1.0)));

    vec4 albedo = texture(sampler2D(_a0, sRepeat), uv0);
    if (use_eye_color != 0)
    {
        albedo.rgb = mix(eye_color.rgb, albedo.rgb, albedo.a);
        albedo.a = 1.0;
    }
    if (alpha_test != 0 && albedo.a < ALPHA_CUTOFF)
        discard;
    albedo.a *= transparency;

    bool chara = use_chara_ambient != 0;
    if (enable_multi_texture != 0 && tex_idx_multi_a >= 0 && multi_tex_calc_type_color == 1)
        albedo.rgb = mix(albedo.rgb, albedo.rgb * albedo_tex_color, sample_g(tex_idx_multi_a, uv0).r);
    else if (!(chara && gambit_enable_team_color != 0))
        albedo.rgb *= albedo_tex_color;

    float charaInk = 0.0;
    if (gambit_enable_team_color != 0 && tex_idx_team >= 0)
    {
        float teamMask = sample_g(tex_idx_team, uv0).r;
        albedo.rgb = mix(albedo.rgb, team_color, teamMask);
    }
    if (chara && two_color_complement_paint_intensity > 0.0)
    {
        float health = 1.0 - two_color_complement_paint_intensity;
        if (texture(sampler2D(_stain, sRepeat), vUV1).r > health)
            albedo.rgb = two_color_complement_color;
    }

    if (unlit != 0)
    {
        if (debugParams.x == 1.0)
        {
            FragColor = vec4(albedo.rgb, albedo.a);
            return;
        }
        FragColor = postParams.x != 0.0 ? albedo : vec4(color_correct(albedo.rgb), albedo.a);
        return;
    }

    if (enable_color_buffer != 0)
    {
        albedo.rgb = mix(albedo.rgb, albedo.rgb * albedo_tex_color, sample_g(tex_idx_multi_a, uv0).r);
    }

    vec3 Ngeo = normalize(vNormal);
    vec3 N = Ngeo;
    if (enable_normal_map != 0)
    {
        vec2 nxy = texture(sampler2D(_n0, sRepeat), uv0).rg * 2.0 - 1.0;
        nxy.y *= NORMAL_Y_SIGN;
        nxy *= normal_map_weight;
        vec3 nt = vec3(nxy, sqrt(clamp(1.0 - dot(nxy, nxy), 0.0, 1.0)));
        N = normalize(cotangent_frame(Ngeo, vWorldPos, uv0) * nt);
    }
    if (chara)
        N = normalize(mix(N, Ngeo, CHARA_INK_FLATTEN * charaInk));

    vec4 spm = enable_specular_mask != 0 ? texture(sampler2D(_s0, sRepeat), uv0) : vec4(1.0);
    vec3 specMask = spm.rgb;
    vec3 specColor = enable_specular != 0 ? specular_color * specular_intensity * specMask : vec3(0.0);
    float roughness = specular_roughness;
    if (enable_specular_mask != 0 && enable_specular_mask_rougness != 0)
        roughness += enable_roughness_specular_mask_inv != 0 ? 1.0 - spm.a : spm.a;
    roughness = clamp(roughness, 0.04, 1.0);
    float f0 = mix(0.5, 0.04, clamp(specular_fresnel_i, 0.0, 1.0));
    bool glass = enable_color_buffer != 0 && color_buffer_as_albedo != 0;
    if (glass)
        f0 = 0.04;
    if (chara)
    {
        roughness = mix(max(roughness, CHARA_MIN_ROUGHNESS), CHARA_INK_ROUGHNESS, charaInk);
        specColor = mix(specColor, vec3(1.0), charaInk);
    }

    vec3 emission = vec3(0.0);
    if (enable_emission != 0)
    {
        emission = emission_color * emission_intensity;
        if (enable_emission_map != 0)
            emission *= tex_idx_emission >= 0 ? sample_g(tex_idx_emission, uv0).rgb : texture(sampler2D(_e0, sRepeat), uv0).rgb;
        if (gambit_enable_albedo_emission != 0)
            emission *= pow(albedo.rgb, vec3(albedo_emission_power));
        emission *= lightScales.y;
    }

    float ink = 0.0;
    if (usePaintMap != 0 && (gambit_paintable != 0 || gambit_wall_paintable != 0))
    {
        vec2 p = sample_paint(paintMap, vUV1);
        float w = fwidth(p.x);
        ink = smoothstep(INK_THRESHOLD - w, INK_THRESHOLD + w, p.x);

        vec4 colors[4] = vec4[4](paintColor0, paintColor1, paintColor2, paintColor3);
        vec3 inkColor = colors[int(p.y)].rgb;

        if (ink > 0.0)
            N = normalize(mix(N, ink_normal(Ngeo, vWorldPos, vUV1), ink));
        albedo.rgb = mix(albedo.rgb, inkColor, ink);
        specColor = mix(specColor, vec3(1.0), ink);
        roughness = mix(roughness, CHARA_INK_ROUGHNESS, ink);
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

    float bakeShadow = 1.0;
    float bakeAO = 1.0;
    vec3 bakeLight = vec3(0.0);
    if (enable_bake_texture != 0)
    {
        if (bake_shadow_type >= 0)
        {
            vec2 sa = texture(sampler2D(_b0, sRepeat), vUV1).rg;
            float ao = bake_shadow_type == 1 ? 1.0 : sa.r;
            float sh = bake_shadow_type == 1 ? sa.r : (bake_shadow_type == 2 ? sa.g : 1.0);
            bakeAO = 1.0 - (1.0 - ao) * ao_density * gsys_bake_opacity;
            bakeShadow = 1.0 - (1.0 - sh) * shadow_density * gsys_bake_opacity;
        }
        if (bake_light_type == 0)
        {
            vec2 rawUV = (vUV1 - gsys_bake_st0.zw) / max(abs(gsys_bake_st0.xy), vec2(1e-6)) * sign(gsys_bake_st0.xy);
            vec4 bl = texture(sampler2D(_g0, sRepeat), rawUV * gsys_bake_st1.xy + gsys_bake_st1.zw);
            bakeLight = bl.rgb * bl.a * gsys_bake_light_scale * BAKE_INDIRECT_SCALE * lightScales.x;
        }
    }

    float dynShadow = enable_dynamic_depth_shadow != 0 ? sample_shadow(vWorldPos, NdotL) : 1.0;
    float cloud = cloud_shadow(vWorldPos);
    float lightShadow = mix(postParams.w, 1.0, min(bakeShadow, dynShadow) * cloud);
    float stageShadow = 1.0 - min(bakeShadow, dynShadow) * cloud;
    float charaShadow = 1.0 - dynShadow * cloud;
    float diff = 0.0;
    vec3 ambient;
    if (chara)
        ambient = irradiance(N, V, normalize(charaHemiDir.xyz), charaSkyColor.rgb, charaGroundColor.rgb, charaShadow, true);
    else
        ambient = (irradiance(N, V, vec3(0.0, 1.0, 0.0), skyColor.rgb, groundColor.rgb, stageShadow, false) * bakeAO + bakeLight) * postParams.z;
    if (gambit_paint_indirect_illumination != 0)
        ambient += paint_indirect_color.rgb * paint_indirect_color.a * paint_indirect_illumination_eff * (1.0 - hemi);

    float a = roughness * roughness;
    float F = f0 + (1.0 - f0) * pow(1.0 - VdotH, 5.0);
    vec3 spec = vec3(0.0);

    vec3 R = reflect(-V, N);
    vec3 env = mix(groundColor.rgb, skyColor.rgb * 1.4, smoothstep(-0.2, 0.4, R.y));
    int envLevels = textureQueryLevels(samplerCube(envCube, sCube));
    if (envLevels > 1)
    {
        float lod = roughness * float(min(envLevels - 1, 6));
        env = decode_env(textureLod(samplerCube(envCube, sCube), env_dir(R), lod+1), envParams.x);
        if (ink > 0.0 && textureQueryLevels(samplerCube(envCubeInk, sCube)) > 1)
            env = mix(env, decode_env(textureLod(samplerCube(envCubeInk, sCube), env_dir(R), lod), envParams.y), ink);
    }
    if (chara && charaInk > 0.0 && envLevels > 1 && textureQueryLevels(samplerCube(envCubeInk, sCube)) > 1)
        env = mix(env, decode_env(textureLod(samplerCube(envCubeInk, sCube), env_dir(R), roughness * float(min(envLevels - 1, 6))), envParams.y), charaInk);
    if (ink > 0.0 && textureQueryLevels(samplerCube(envCubeInk, sCube)) <= 1)
        env += ink * ink_highlights(R, roughness);
    float Fa = f0 + (max(1.0 - roughness, f0) - f0) * pow(1.0 - NdotV, 5.0);
    vec3 envSpec = env * Fa * specColor * (1.0 - roughness * 0.7) * bakeAO;
    if (chara)
    {
        float rim = clamp(1.0 - NdotV, 0.0, 1.0);
        float fres = mix(pow(rim, max(light_fresnel_power, 0.01)),
                         CHARA_INK_FRESNEL_SCALE * pow(rim, CHARA_INK_FRESNEL_POWER), charaInk);
        envSpec = env * specColor * fres * (gambit_enable_conservation_spec_energy != 0 ? clamp(1.0 - roughness, 0.0, 1.0) : 1.0) * (1.0 - charaHemiDir.w * charaShadow);
    }
    if (!chara)
    {
        float rim = clamp(1.0 - NdotV, 0.0, 1.0);
        float fres = mix(pow(rim, max(light_fresnel_power, 0.01)),
                         CHARA_INK_FRESNEL_SCALE * pow(rim, CHARA_INK_FRESNEL_POWER), ink);
        envSpec = env * (specColor * mix(1.0, 1.0 / max(specular_intensity, 1e-4), ink)) * fres
                * (gambit_enable_conservation_spec_energy != 0 ? clamp(1.0 - roughness, 0.0, 1.0) : 1.0)
                * (1.0 - charaHemiDir.w * stageShadow);
    }

    vec3 lightFres = vec3(0.0);
    if (gambit_enable_light_fresnel != 0 && !glass && !chara)
        lightFres = albedo.rgb * sunColor.rgb * sunSpecular.rgb * pow(1.0 - NdotV, light_fresnel_power) * clamp(NdotL + 0.5, 0.0, 1.0) * 0.35 * lightShadow;

    vec3 edge = vec3(0.0);
    if (enable_edge_light != 0)
    {
        vec3 edgeTint = chara ? irradiance(N, V, normalize(charaHemiDir.xyz), charaSkyColor.rgb, charaGroundColor.rgb, 0.0, true)
                              : irradiance(N, V, vec3(0.0, 1.0, 0.0), skyColor.rgb, groundColor.rgb, 0.0, false);
        edge = edge_light_color * edge_light_intensity
             * pow(clamp(1.0 - NdotV, 0.0, 1.0), edge_light_sharpness * 10.0)
             * mix(vec3(1.0), edgeTint, edge_light_rim_i);
    }
    vec3 transmit = vec3(0.0);
    if (enable_opa_trans != 0)
    {
        float t = (enable_opa_trans_tex != 0 && tex_idx_transmit >= 0) ? sample_g(tex_idx_transmit, uv0).r : 1.0;
        vec3 tc = gambit_enable_team_color_transmit != 0 ? offset_team_color(team_color) : transmit_color;
        float sh = mix(1.0, chara ? 1.0 - charaShadow : lightShadow, transmit_shadow_intensity);
        float back = pow(clamp(dot(V, -L), 0.0, 1.0), 4.0) * sh;
        float rim = enable_opa_trans_edge_eff != 0 ? pow(1.0 - NdotV, transmit_edge_power) * transmit_edge_intensity : 0.0;
        vec3 lightIn = sunColor.rgb * back + (ambient + sunColor.rgb * NdotLc * sh) * rim;
        transmit = tc * transmit_intensity * t * lightIn * TRANSMIT_SCALE;
    }

    vec3 diffuseLit = albedo.rgb * (ambient + sunColor.rgb * diff);
    if (usePaintMap != 0)
        diffuseLit *= blob_shadow(vWorldPos);
    if (gambit_enable_conservation_spec_energy != 0 && !chara)
        diffuseLit *= 1.0 - Fa;

    if (enable_color_buffer != 0)
    {
        mat3 v = mat3(view);
        float strength = refraction_intensity > 0.0 ? refraction_intensity : REFRACTION_STRENGTH;
        vec2 offset = ((v * N).xy - (v * Ngeo).xy) * strength;
        vec2 screenUV = gl_FragCoord.xy / vec2(textureSize(sampler2D(colorBuffer, sClamp), 0));
        vec3 behind = texture(sampler2D(colorBuffer, sClamp), screenUV + offset).rgb;
        if (color_buffer_as_albedo != 0)
            diffuseLit = behind * albedo_tex_color;
        else
            diffuseLit = mix(behind * albedo.rgb, diffuseLit, clamp(transparency, 0.0, 1.0));
    }

    vec3 color = diffuseLit
               + spec * sunColor.rgb * sunSpecular.rgb
               + envSpec
               + lightFres
               + edge
               + transmit
               + emission;
    if (chara)
        color += team_color * CHARA_INK_GLOW * charaInk;
    if (chara)
        color *= mix(vec3(1.0), CHARA_AO_COLOR, 1.0 - bakeAO);

    if (enable_fog != 0 && !glass)
    {
        vec3 viewPos = (view * vec4(vWorldPos, 1.0)).xyz;
        for (int i = 0; i < 4; ++i)
        {
            if (fogRanges[i].z == 0.0)
                continue;
            float d = fogRanges[i].z > 1.5 ? -dot(vWorldPos, fogDirs[i].xyz) : dot(viewPos, fogDirs[i].xyz);
            float span = fogRanges[i].y - fogRanges[i].x;
            float t = clamp((d - fogRanges[i].x) / (abs(span) < 1e-4 ? 1e-4 : span), 0.0, 1.0);
            color = mix(color, fogColors[i].rgb, t * t * (3.0 - 2.0 * t) * fogColors[i].a);
        }
    }

    int view = int(debugParams.x + 0.5);
    if (view != 0)
    {
        float shadowView = chara ? 1.0 - charaShadow : lightShadow;
        vec3 dbg = color;
        if (view == 1) dbg = albedo.rgb;
        if (view == 2) dbg = N * 0.5 + 0.5;
        if (view == 3) dbg = vec3(roughness);
        if (view == 4) dbg = specColor;
        if (view == 5) dbg = env;
        if (view == 6) dbg = envSpec + spec * sunColor.rgb;
        if (view == 7) dbg = diffuseLit;
        if (view == 8) dbg = ambient + sunColor.rgb * diff;
        if (view == 9) dbg = emission;
        if (view == 10) dbg = edge + transmit + lightFres;
        if (view == 11) dbg = vec3(shadowView);
        if (view == 12) dbg = vec3(bakeAO);
        if (view == 13) dbg = vec3(max(ink, charaInk));
        if (view == 14) dbg = bakeLight;
        FragColor = vec4(dbg, albedo.a);
        return;
    }

    if (any(isnan(color)) || any(isinf(color)))
        color = vec3(0.0);

    FragColor = postParams.x != 0.0 ? vec4(color, albedo.a) : vec4(color_correct(tonemap(color)), albedo.a);
}