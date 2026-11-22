#pragma once

#include "animation/pose.hpp"
#include "graphics/model.hpp"

#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

class Engine;

struct MaterialAnimTrack
{
    std::string clip;
    float time = 0.0f;
    float speed = 1.0f;
    bool loop = false;
    bool hold = false;
};

struct MaterialAnimator
{
    int followLayer = 0;
    int upperLayer = -1;
    std::string fallbackClip;
    bool ownPatterns = false;
    std::vector<MaterialAnimTrack> tracks;
    std::vector<int> applied;

    void play(std::string clip, bool loop = false, float speed = 1.0f);
    void hold_frame(std::string clip, float frame);
    void stop(std::string_view clip);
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

    std::string trigger;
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

    AnimationRef currentAnimation = invalid_ref;
    float animationTime = 0;
    float animationSpeed = 1.0f;

    int currentTransition = -1;
    AnimationRef nextAnimation;
    float transitionTime = -1;

    float nextAnimationTime = 0;
    float nextAnimationSpeed = 0;

    bool transitioning() const { return currentTransition >= 0; }

    void queue_transition(int transitionIndex, AnimationRef destClip);
    void complete_transition(const AnimationTransition& t);
};

struct PoseBlend
{
    std::vector<NodeTRS> from;
    float seconds = 0.0f;
    float time = 0.0f;
    bool pending = false;

    bool active() const { return pending || !from.empty(); }
    float progress() const { return active() && seconds > 0.0f ? time / seconds : 1.0f; }
};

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

    AnimationRef mixAnimation = AnimationHandler::invalid_ref;
    float mixWeight = 0.0f;
    bool stopped = false;
    bool blended = false;
    PoseBlend blend;

    void play(AnimationRef clip, float blendSeconds, float startTime = 0.0f, float speed = 1.0f);
    void stop(float blendSeconds);
    void clear_blend();
    bool playing() const { return enabled && !stopped && handler.currentAnimation.valid(); }

    const std::string& target_clip(const graphics::ModelCache& models) const;
    bool busy(const graphics::ModelCache& models) const;
};

struct Animator
{
    std::vector<AnimationLayer> layers;

    bool playing = true;
    std::vector<NodeTRS> shown;
};
