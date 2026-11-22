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

MapScene setup_map(Engine& engine, ecs::Entity map, fx::PaintMgr& paint, const std::string& mapFile);
