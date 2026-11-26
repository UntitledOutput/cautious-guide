#pragma once
#include "formats/aamp.hpp"
#include "formats/byaml.hpp"
#include "formats/text_params.hpp"
#include "graphics/model_data.hpp"
#include "graphics/render_types.hpp"
#include "physics/mesh.hpp"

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
    std::vector<byte> lmap_lut(int size = 64) const;

    bool ccEnabled = false;
    float ccSaturation = 1.0f;
    float ccBrightness = 1.0f;
    float ccGamma = 1.0f;
    float ccContrast = 1.0f;
    math::vec3 ccTint{1, 1, 1};

    std::string envSetting;

    std::string sunName;
    math::vec4 sunSpecular{1, 1, 1, 1};
    math::vec4 sunBackside{0, 0, 0, 1};
    math::vec4 ambientColor{0, 0, 0, 1};
    float ambientIntensity = 0.0f;

    struct Fog
    {
        std::string name;
        math::vec4 color{1, 1, 1, 0};
        float start = 0.0f;
        float end = 0.0f;
        math::vec3 direction{0, 0, -1};
        bool world = false;
    };

    std::vector<Fog> fogs;

    float bakeLightIntensity = 1.0f;
    float emissionIntensity = 1.0f;
    float lightPrePassDiffuse = 1.0f;
    float lightPrePassSpecular = 1.0f;
    float lightPrePassShadow = 0.0f;

    std::string shadowLightName;
    bool hasShadowDirection = false;
    math::vec3 shadowToLight{0, 1, 0};

    struct LightMap
    {
        bool found = false;
        std::string hemiName;
        std::string sunName;
        float hemiMip0 = 1.0f, hemiMip1 = 1.0f;
        float sunMip0 = 1.0f, sunMip1 = 0.0f;
        float ambMip0 = 1.0f, ambMip1 = 1.0f;
        int sunLut = 0;
        bool rimEnable = false;
        float rimEffect = 0.0f;
        float rimWidth = 1.0f;
        float rimAngle = 1.0f;
        float rimPow = 1.0f;
        std::string rimLight;
        bool rimFound = false;
        math::vec3 rimToLight{0, 1, 0};
        math::vec3 rimColor{0, 0, 0};
        Curve sunCurve{};
        bool hasSunCurve = false;
    };

    LightMap lmapStage;
    LightMap lmapChara;

    struct Projection
    {
        bool enabled = false;
        std::string name;
        int type = 0;
        math::vec3 viewPos{0, 1000, 0};
        math::vec3 viewAt{0, 0, 0.1f};
        math::vec3 viewUp{0, 0, 1};
        float zNear = 1.0f;
        float zFar = 10000.0f;
        float aspect = 1.0f;
        float fovy = 45.0f;
        float height = 1000.0f;
        math::vec2 scale{1, 1};
        math::vec2 velocity{0, 0};
        math::vec2 swingAmp{0, 0};
        int swingCycX = 0;
        int swingCycY = 0;
        math::vec2 trans{0, 0};
        float rotSpeed = 0.0f;
        float rotate = 0.0f;
        bool repeat = true;
        math::vec4 bright{1, 1, 1, 1};
        float density = 1.0f;
    };

    std::array<Projection, 2> projections{};

    math::vec3 sealDir{0, -1, 0};
    float sealBokeh = 10.0f;
    bool sealForceY0 = false;
    bool sealAlphaOut = false;
    float sealAlphaOutStart = 0.0f;
    float sealAlphaOutEnd = 1000.0f;

    bool hasAutoExposure = false;
    float aeBlendUp = 0.15f;
    float aeBlendDown = 0.025f;
    float aeMid = 0.3f;
    float aeRangeMin = 0.25f;
    float aeRangeMax = 5.0f;
    math::vec2 aeOffset{0, 0};
    math::vec2 aeScale{1, 1};

    math::vec4 bloomBalance{1, 1, 1, 1};
    bool bloomLuminanceOffset = false;
    float bloomLuminance = 1.0f;
    float bloomExpand = 1.0f;

    bool ccFromCcrex = false;
    float ccHue = 0.0f;
    bool ccToycam = false;
    math::vec3 ccOffset1{0, 0, 0};
    math::vec3 ccOffset2{0, 0, 0};
    math::vec3 ccLevel1{1, 1, 1};
    math::vec3 ccLevel2{1, 1, 1};
    math::vec3 ccMul{1, 1, 1};
    float ccSat1 = 1.0f;
    float ccSat2 = 1.0f;
    float ccToyBrightness = 1.0f;

    struct Flare
    {
        bool large = false;
        std::string name;
        std::string modelName;
        std::string bonePrefix;
        std::string materialPrefix;
        int preset = 0;
        math::vec3 offset{0, 0, 0};
        math::vec3 direction{0, 0, 1};
    };

    std::vector<Flare> flares;
};

struct MapCubemap
{
    std::string name;
    math::vec3 position{0, 0, 0};
    float zNear = 1.0f;
    float zFar = 50000.0f;
};

struct StageResources
{
    std::vector<graphics::ModelHandle> models;
    std::vector<physics::MeshId> collisionMeshes;
    std::vector<graphics::TextureHandle> textures;
    std::vector<std::string> archives;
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
    std::vector<graphics::CameraAnimData> sceneCameras;
    float paintArea = 0.0f;
    StageResources resources;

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
    math::vec4 aUi{0.92f, 0.62f, 0.37f, 1.0f};
    math::vec4 bUi{0.31f, 0.31f, 0.78f, 1.0f};
    math::vec4 neutralUi{1.0f, 1.0f, 0.0f, 1.0f};
};

std::vector<std::string> team_color_sets(Engine& engine, std::string_view prefix);

TeamColors load_team_colors(Engine& engine, std::string_view set = "Vss_Regular_OrangeBlue_Default");

MapScene load_map_scene(Engine& engine, const std::string& mapFileName);