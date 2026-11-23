#pragma once
#include "formats/aamp.hpp"
#include "formats/byaml.hpp"
#include "formats/text_params.hpp"

#include <array>
#include <initializer_list>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class Engine;

struct MapObject
{
    std::string id;
    std::string unitName;
    std::string modelName;
    std::string layer;
    math::vec3 position{0, 0, 0};
    math::vec3 rotationDeg{0, 0, 0};
    math::vec3 scale{1, 1, 1};
    int32_t team = -1;
    ByamlNode node;
};

struct MapRail
{
    std::string id;
    std::string layer;
    bool closed = false;
    std::vector<math::vec3> points;
    ByamlNode node;
};

struct MapEnvSet
{
    std::string archive;
    std::string name;
    std::unordered_map<std::string, aamp::File> files;
    std::vector<std::string> skyModels;

    const aamp::File* get(std::string_view ext) const;
};

struct MapLighting
{
    math::vec3 sunDirection{0, -1, 0};
    math::vec4 sunColor{1, 1, 1, 1};
    float sunIntensity = 1.0f;
    math::vec4 skyColor{1, 1, 1, 1};
    math::vec4 groundColor{0, 0, 0, 1};
    float hemisphereIntensity = 1.0f;
    math::vec4 charaSkyColor{1, 1, 1, 1};
    math::vec4 charaGroundColor{0, 0, 0, 1};
    float charaHemisphereIntensity = 1.0f;
    math::vec3 charaHemisphereDir{0, 1, 0};
    bool hasCharaHemisphere = false;
    float specularShadowEffect = 1.0f;
    math::vec4 fogColor{1, 1, 1, 0};
    float fogStart = 0.0f;
    float fogEnd = 0.0f;
    math::vec4 fog2Color{1, 1, 1, 0};
    float fog2Start = 0.0f;
    float fog2End = 0.0f;

    bool cloudEnabled = false;
    std::string cloudProjector;
    float cloudDensity = 0.0f;
    float cloudSize = 1000.0f;
    math::vec2 cloudScale{1, 1};
    math::vec2 cloudVelocity{0, 0};

    math::vec4 sealColor{0.75f, 0.75f, 0.75f, 1.0f};
    float sealAlphaMax = 0.25f;

    struct Illuminant
    {
        math::vec3 toLight{0, 1, 0};
        math::vec3 color{1, 1, 1};
        float intensity = 0.0f;
        float radius = 0.01f;
    };

    std::vector<Illuminant> inkIlluminants;

    bool bloomEnabled = false;
    float bloomIntensity = 0.0f;
    int bloomIterations = 5;

    bool dofEnabled = false;
    float dofStart = 250.0f;
    float dofEnd = 5000.0f;
    float dofLevel = 1.0f;

    struct Curve
    {
        u32 numUse = 0;
        u32 type = 0;
        std::array<float, 30> f{};
    };

    std::array<Curve, 4> ccCurves{};
    bool ccHasCurves = false;
    std::vector<byte> cc_lut(int size = 256) const;

    bool ccEnabled = false;
    float ccSaturation = 1.0f;
    float ccBrightness = 1.0f;
    float ccGamma = 1.0f;
    float ccContrast = 1.0f;
    math::vec3 ccTint{1, 1, 1};
};

struct MapCubemap
{
    std::string name;
    math::vec3 position{0, 0, 0};
    float zNear = 1.0f;
    float zFar = 50000.0f;
};

struct MapScene
{
    std::string fileName;
    std::string fieldName;
    std::vector<std::string> fieldModels;
    ByamlNode info;
    std::vector<MapObject> objects;
    std::vector<MapRail> rails;
    TextParams paint;
    MapEnvSet env;

    std::vector<const MapObject*> objects_in(std::initializer_list<std::string_view> layers) const;
    std::vector<const MapObject*> objects_named(std::string_view unitName) const;
    MapLighting lighting() const;
    std::vector<MapCubemap> cubemaps() const;
};

struct TeamColors
{
    math::vec4 a{0.812f, 0.345f, 0.110f, 1.0f};
    math::vec4 b{0.078f, 0.078f, 0.580f, 1.0f};
    math::vec4 neutral{1.0f, 1.0f, 0.0f, 1.0f};
};

TeamColors load_team_colors(Engine& engine, std::string_view set = "Vss_Regular_OrangeBlue_Default");

MapScene load_map_scene(Engine& engine, const std::string& mapFileName);
