#pragma once

#include "animation/pose.hpp"
#include "ecs/world.hpp"
#include "graphics/model.hpp"

#include <string>
#include <utility>
#include <vector>

namespace animation
{
    void run_animators(ecs::World& world, const graphics::ModelCache& models, float dt);
    void chain_node(Pose& pose, const graphics::ModelAsset& asset, u32 node);
    void chain_pose(Pose& pose, const graphics::ModelAsset& asset);
    void bind_pose_follower(ecs::World& w, const graphics::ModelCache& models, ecs::Entity follower, ecs::Entity source,
                            const std::vector<std::pair<std::string, std::string>>& remap = {}, bool mirrorX = false);
    void follow_poses(ecs::World& w, const graphics::ModelCache& models);
    void run_material_anims(ecs::World& world, const graphics::ModelCache& models, graphics::RenderMgr& r, float dt);
}
