#pragma once

#include "ecs/entity.hpp"
#include "math/matrix.hpp"
#include "math/quaternion.hpp"
#include "math/vector.hpp"

#include <functional>
#include <vector>

namespace graphics
{
    struct ModelAsset;
}

struct NodeTRS
{
    math::vec3 t;
    math::quat r;
    math::vec3 s;
    bool compensate = false;
};

struct Pose
{
    std::vector<NodeTRS> local;
    std::vector<math::mat4> nodeWorld;
    std::vector<u8> nodeVisible;
};

struct PoseEditor
{
    using Edit = std::function<void(ecs::Entity, Pose&, const graphics::ModelAsset&, float)>;

    Edit beforeChain;
    Edit afterChain;
};

struct PoseFollower
{
    ecs::Entity source = ecs::null_entity;
    std::vector<u32> sourceNode;
    std::vector<math::mat4> offset;
};
