#pragma once
#include "loaders/aamp.hpp"
#include "loaders/byaml.hpp"
#include "loaders/text_params.hpp"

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
    math::vec4 fogColor{1, 1, 1, 0};
    float fogStart = 0.0f;
    float fogEnd = 0.0f;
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

MapScene load_map_scene(Engine& engine, const std::string& mapFileName);
