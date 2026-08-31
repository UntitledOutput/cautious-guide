#pragma once

#include "core/types.hpp"
#include "ecs/world.hpp"

#include <cstdint>

namespace scene
{
    struct Hierarchy
    {
        ecs::Entity parent = ecs::null_entity;
        ecs::Entity firstChild = ecs::null_entity;
        ecs::Entity nextSibling = ecs::null_entity;
        ecs::Entity prevSibling = ecs::null_entity;
        u32 parentNode = UINT32_MAX;
    };

    void detach(ecs::World& world, ecs::Entity child);
    void attach(ecs::World& world, ecs::Entity child, ecs::Entity parent, u32 node = UINT32_MAX);
    void destroy_recursive(ecs::World& world, ecs::Entity root);
}
