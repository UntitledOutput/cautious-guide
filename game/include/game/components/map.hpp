#pragma once

#include <game/map_scene.hpp>

#include "engine.hpp"
#include "core/ecs.hpp"
#include "fx/paint.hpp"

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
    float extent = 250.0f;
    float depthRange = 3000.0f;
    float bias = 0.0015f;
    float strength = 1.0f;
};
struct SceneFx
{
    math::vec2 cloudVelocity{0, 0};
    double startTime = -1.0;
};

void update_scene_fx(Engine& engine, math::vec3 focus);

void update_sun_shadows(Engine& engine, math::vec3 focus);

void capture_env_probes(Engine& engine);

MapScene setup_map(Engine& engine, ecs::Entity map, fx::PaintMgr& paint, const std::string& mapFile);
