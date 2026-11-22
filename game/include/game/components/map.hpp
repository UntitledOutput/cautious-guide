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

void capture_env_probes(Engine& engine);

MapScene setup_map(Engine& engine, ecs::Entity map, fx::PaintMgr& paint, const std::string& mapFile);
