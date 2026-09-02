#pragma once
#include "ecs/world.hpp"
#include "graphics/model.hpp"

#include <string_view>

namespace scene
{
    math::mat4 node_matrix(ecs::World& w, const graphics::ModelCache& models, ecs::Entity e, u32 node);
    void propagate(ecs::World& w, const graphics::ModelCache& models, ecs::Entity e, const math::mat4& parent_matrix,
                   float alpha = 1.0f);
    void update_world_transforms(ecs::World& w, const graphics::ModelCache& models, float alpha = 1.0f);

    void store_previous_transforms(ecs::World& w);
    void snap_interpolation(ecs::World& w, ecs::Entity e);
    math::vec3 interpolated_position(ecs::World& w, ecs::Entity e, float alpha);

    u32 find_node(const graphics::ModelCache& models, graphics::ModelHandle model, std::string_view name);
    math::mat4 node_world_matrix(ecs::World& w, const graphics::ModelCache& models, ecs::Entity e, u32 node);
}
