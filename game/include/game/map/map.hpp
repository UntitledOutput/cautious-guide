#pragma once

#include "core/engine.hpp"
#include "ecs/world.hpp"
#include "formats/bfres/bfres_file.hpp"
#include "fx/paint.hpp"
#include "game/map/map_scene.hpp"

#include <string>
#include <vector>

struct KclFile;

struct Map
{
    graphics::TextureHandle uvMapImage;
    ecs::Entity model;
};

struct EnvProbe
{
    graphics::TextureHandle cube = 0;
    math::vec3 position{0, 0, 0};
    float zNear = 1.0f;
    float zFar = 50000.0f;
    std::string sampler;
    bool captured = false;
};

struct SunShadow
{
    graphics::RenderTargetHandle target = graphics::invalid_handle;
    int size = 1024;
    float extent = 120.0f;
    float depthRange = 1500.0f;
    float bias = 0.0015f;
    float strength = 1.0f;
};

struct SceneFx
{
    math::vec2 cloudVelocity{0, 0};
    std::array<MapLighting::Projection, 2> projections{};
    double startTime = -1.0;
};

void update_scene_fx(Engine& engine, math::vec3 focus);

void update_sun_shadows(Engine& engine, math::vec3 focus);

void capture_env_probes(Engine& engine);

struct MapObjectPrefab
{
    std::string unitName;
    graphics::ModelData data;
    const KclFile* kcl = nullptr;
    graphics::ModelHandle model = graphics::invalid_model;
    bool valid = false;
};

struct MapPrefetch
{
    MapScene scene;
    std::string mapId;
    const KclFile* kcl = nullptr;
    BfresModel mapData;
    std::vector<std::string> mapModelNames;
    std::vector<std::string> skeletalAnimNames;
    graphics::ModelData skyData;
    std::string skyName;
    std::vector<MapObjectPrefab> objects;
};

struct MapBuild
{
    MapPrefetch data;
    MapScene scene;
    int stage = 0;
    size_t index = 0;
    ecs::Entity mainModel = ecs::null_entity;
    graphics::ModelHandle mainHandle = graphics::invalid_model;
};

MapPrefetch prefetch_map(Engine& engine, const std::string& mapFile);
MapBuild begin_map_build(MapPrefetch&& data);
bool step_map_build(Engine& engine, fx::PaintMgr& paint, MapBuild& build);

MapScene setup_map(Engine& engine, ecs::Entity map, fx::PaintMgr& paint, MapPrefetch&& data);

void release_stage(Engine& engine, StageResources& resources);
