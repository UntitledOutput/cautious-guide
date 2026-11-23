#pragma once

#include "ecs/entity.hpp"
#include "math/vector.hpp"

class Engine;

struct AimRay
{
    math::vec3 origin, dir, target;
};

AimRay camera_aim(Engine& engine, ecs::Entity player, float range);
