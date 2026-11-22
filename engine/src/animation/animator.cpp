#include "animation/animator.hpp"

#include "core/engine.hpp"

#include <algorithm>
#include <span>
#include <string>
#include <string_view>
#include <vector>

void MaterialAnimator::play(std::string clip, bool loop, float speed)
{
    stop(clip);
    tracks.push_back({std::move(clip), 0.0f, speed, loop, false});
}

void MaterialAnimator::hold_frame(std::string clip, float frame)
{
    stop(clip);
    tracks.push_back({std::move(clip), frame / 60.0f, 0.0f, false, true});
}

void MaterialAnimator::stop(std::string_view clip)
{
    std::erase_if(tracks, [&](const MaterialAnimTrack& t) { return t.clip == clip; });
}

void LayerMask::set_mask(graphics::ModelHandle handle, Engine& engine, std::span<const std::string> boneNames)
{
    const auto& model = engine.models().get(handle);
    for (const auto& name : boneNames)
    {
        for (u32 i = 0; i < model.nodes.size(); ++i)
        {
            if (model.nodes[i].name == name)
            {
                includedBones.insert(i);
                break;
            }
        }
    }
}

void LayerMask::set_mask_hierarchy(graphics::ModelHandle handle, Engine& engine, std::span<const std::string> roots,
                                   std::span<const std::string> excluded)
{
    const auto& nodes = engine.models().get(handle).nodes;
    auto listed = [](std::span<const std::string> names, const std::string& n)
    { return std::find(names.begin(), names.end(), n) != names.end(); };
    std::vector<bool> in(nodes.size(), false);
    for (size_t i = 0; i < nodes.size(); ++i)
    {
        const int parent = nodes[i].parent;
        in[i] =
            !listed(excluded, nodes[i].name) && (listed(roots, nodes[i].name) || (parent >= 0 && in[size_t(parent)]));
        if (in[i])
            includedBones.insert(u32(i));
    }
}

void AnimationLayer::play(AnimationRef clip, float blendSeconds, float startTime, float speed)
{
    handler.currentAnimation = clip;
    handler.animationTime = startTime;
    handler.animationSpeed = speed;
    handler.currentTransition = -1;
    handler.nextAnimation = AnimationHandler::invalid_ref;
    queuedTriggers.clear();
    mixAnimation = AnimationHandler::invalid_ref;
    mixWeight = 0.0f;
    stopped = false;
    blended = true;
    blend.seconds = blendSeconds;
    blend.time = 0.0f;
    blend.pending = true;
}

void AnimationLayer::stop(float blendSeconds)
{
    if (stopped)
        return;
    stopped = true;
    blended = true;
    queuedTriggers.clear();
    blend.seconds = blendSeconds;
    blend.time = 0.0f;
    blend.pending = true;
}

void AnimationLayer::clear_blend()
{
    blend = {};
    mixAnimation = AnimationHandler::invalid_ref;
    mixWeight = 0.0f;
    stopped = false;
}

const std::string& AnimationLayer::target_clip(const graphics::ModelCache& models) const
{
    static const std::string none;
    if (stopped)
        return none;
    const AnimationRef& ref = handler.transitioning() ? handler.nextAnimation : handler.currentAnimation;
    return ref.valid() ? ref.get(models).name : none;
}

bool AnimationLayer::busy(const graphics::ModelCache& models) const
{
    if (stopped)
        return false;
    const AnimationRef& ref = handler.transitioning() ? handler.nextAnimation : handler.currentAnimation;
    if (!ref.valid())
        return false;
    const auto& clip = ref.get(models);
    const float t = handler.transitioning() ? handler.nextAnimationTime : handler.animationTime;
    return !clip.loop && t < clip.duration;
}

const graphics::AnimationData& AnimationRef::get(const graphics::ModelCache& cache) const
{
    return cache.get(model).animations[index];
}

AnimationRef AnimationRef::from_name(graphics::ModelHandle model, std::string_view name,
                                     const graphics::ModelCache& cache)
{
    const auto& anims = cache.get(model).animations;
    for (u32 i = 0; i < anims.size(); ++i)
        if (anims[i].name == name)
            return {model, i};
    return {graphics::invalid_model, 0};
}

void AnimationHandler::complete_transition(const AnimationTransition& t)
{
    currentAnimation = nextAnimation;
    animationTime = nextAnimationTime;
    animationSpeed = t.destinationSpeed;
    currentTransition = -1;
    nextAnimation = {};
}

void AnimationHandler::queue_transition(int transitionIndex, AnimationRef destClip)
{
    currentTransition = transitionIndex;
    nextAnimation = destClip;
    transitionTime = 0.0f;
    nextAnimationTime = 0.0f;
}
