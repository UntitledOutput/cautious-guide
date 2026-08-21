#pragma once
#include "model.hpp"
#include "render.hpp"
#include <unordered_map>
#include <unordered_set>

struct ModelRenderer
{
    graphics::ModelHandle model = graphics::invalid_model;
    std::vector<graphics::MaterialHandle> overrides; // per material slot, invalid_material keeps the default
    bool visible = true;
};



struct NodeTRS
{
    math::vec3 t;
    math::quat r;
    math::vec3 s;
};

struct Pose
{
    std::vector<NodeTRS> local;
    std::vector<math::mat4> nodeWorld;
};

struct LayerMask
{
    enum LayerMaskType
    {
        Override = 0,
        Additive
    };

    std::unordered_set<std::string> includedBones;
    LayerMaskType type;
};

struct AnimationHandler
{
    enum TransitionType
    {
        PlayThenChange = 0,
        Lerp,
        Instant,
    };

    // current clip
    graphics::AnimationData& currentAnimation;
    float normalizedAnimationTime;

    // transitions
    TransitionType transition = PlayThenChange;
    float animationTime;
    float animationLength;
};

// layer for the animator, specifically for layer masks
struct AnimationLayer
{
    LayerMask layerMask;
    bool enabled = true;
};

struct Animator
{
    graphics::ModelHandle animationModel = graphics::invalid_model;
    u32 clip = 0;
    float time = 0.0f;
    float speed = 1.0f;
    bool loop = true;
    bool playing = true;
};
