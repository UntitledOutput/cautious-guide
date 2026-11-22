#pragma once

#include "animation/animator.hpp"
#include "animation/pose.hpp"
#include "ecs/world.hpp"
#include "graphics/model.hpp"

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace animation
{
    using ModelClips = std::function<const std::vector<graphics::AnimationData>&(graphics::ModelHandle)>;

    struct MaterialAnimUse
    {
        int index = 0;
        float frame = 0.0f;
        bool params = true;
        bool patterns = true;
    };

    struct ActiveAnims
    {
        std::vector<MaterialAnimUse> material;
        std::vector<std::pair<int, float>> visibility;
    };

    void run_layers(Animator& animator, Pose& pose, const graphics::ModelAsset& asset, const ModelClips& clips,
                    bool evaluate, float step);
    ActiveAnims followed_anims(MaterialAnimator& material, const Animator* animator, const graphics::ModelAsset& asset,
                               const ModelClips& clips);
    void run_animators(ecs::World& world, const graphics::ModelCache& models, float dt);
    void chain_node(Pose& pose, const graphics::ModelAsset& asset, u32 node);
    void chain_pose(Pose& pose, const graphics::ModelAsset& asset);
    void bind_pose_follower(ecs::World& w, const graphics::ModelCache& models, ecs::Entity follower, ecs::Entity source,
                            const std::vector<std::pair<std::string, std::string>>& remap = {}, bool mirrorX = false);
    void follow_poses(ecs::World& w, const graphics::ModelCache& models);
    void run_material_anims(ecs::World& world, const graphics::ModelCache& models, graphics::RenderMgr& r, float dt);
}
