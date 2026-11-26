#pragma once

#include "core/engine.hpp"
#include "ecs/world.hpp"
#include "fx/paint.hpp"

#include <vector>

struct InkEmitter
{
    int color = 0;
    float splatSize = 1.5f;
    std::vector<int> stamps;
    float heightRange = 0.0f;
    ecs::Entity owner = ecs::null_entity;
};
