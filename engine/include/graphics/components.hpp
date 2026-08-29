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
    bool castShadow = true;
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

struct PoseFollower
{
    ecs::Entity source = ecs::null_entity;
    std::vector<u32> sourceNode; // per node of this model, UINT32_MAX keeps the rest pose
    std::vector<math::mat4> offset; // from the followed bone to this one at rest
};

struct LayerMask
{
    enum LayerMaskType
    {
        Override = 0,
        Additive
    };

    std::unordered_set<u32> includedBones;
    LayerMaskType type = Override;

    void set_mask(graphics::ModelHandle handle, Engine& engine, std::span<const std::string> boneNames);
    void set_mask_hierarchy(graphics::ModelHandle handle, Engine& engine, std::span<const std::string> roots,
                            std::span<const std::string> excluded = {});
};

enum TransitionType
{
    PlayThenChange = 0,
    Instant,
};

struct AnimationTransition
{
    std::string sourceName;
    std::string destinationName;

    float destinationSpeed = 1.0f;
    TransitionType type = PlayThenChange;
    float duration = 0.0f;
    bool syncTime = false;
    
    std::string trigger; // if empty, and the transition type is PlayThenChange, the transition is queued
};

struct AnimationRef
{
    graphics::ModelHandle model;
    u32 index;

    bool valid() const { return model != graphics::invalid_model; }
    const graphics::AnimationData& get(const graphics::ModelCache& cache) const;
    static AnimationRef from_name(graphics::ModelHandle model, std::string_view name,
                                  const graphics::ModelCache& cache);

};




struct AnimationHandler
{
    constexpr static AnimationRef invalid_ref = AnimationRef{graphics::invalid_model, 0};

    // current clip
    AnimationRef currentAnimation = invalid_ref;
    float animationTime = 0;
    float animationSpeed = 1.0f;

    // transitions
    int currentTransition = -1;
    AnimationRef nextAnimation;
    float transitionTime = -1;

    float nextAnimationTime = 0;
    float nextAnimationSpeed = 0;

    bool transitioning() ret(currentTransition >= 0) 
    void queue_transition(int transitionIndex, AnimationRef destClip);
    void complete_transition(const AnimationTransition& t);

};



// layer for the animator, specifically for layer masks
struct AnimationLayer
{
    AnimationHandler handler = {};
    LayerMask layerMask = {};
    std::vector<AnimationTransition> transitions;

    bool enabled = true;
    std::vector<std::string> queuedTriggers;

    float weight = 1.0f;
    float targetWeight = 1.0f;
    float weightFadeTime = 0.15f;

    const std::string& target_clip(const graphics::ModelCache& models) const;
    bool busy(const graphics::ModelCache& models) const; // a non-looping clip is still playing
};

struct Animator
{
    std::vector<AnimationLayer> layers;

    bool playing = true;
};
