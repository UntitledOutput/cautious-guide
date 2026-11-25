#include "animation/animator.hpp"
#include "animation/pose.hpp"
#include "game/free_cam.hpp"
#include "game/game.hpp"
#include "game/map/map.hpp"
#include "game/paint.hpp"
#include "game/player/player.hpp"
#include "game/weapons/weapon_params.hpp"
#include "graphics/model_renderer.hpp"
#include "math/math.hpp"
#include "scene/transform.hpp"
#include "scene/transform_system.hpp"

#include <array>
#include <string>
#include <string_view>

void setup_squid_animator(Engine& engine, ecs::Entity model)
{
    auto& w = engine.world();
    const auto handle = w.get<ModelRenderer>(model).model;
    const auto& models = engine.models();

    w.add<Pose>(model);
    auto& animator = w.add<Animator>(model);

    AnimationLayer body;
    body.handler.currentAnimation = AnimationRef::from_name(handle, "Sqd_Wait", models);
    for (const auto& clip : models.get(handle).animations)
    {
        AnimationTransition t;
        t.sourceName = "*";
        t.destinationName = clip.name;
        t.trigger = clip.name;
        t.type = PlayThenChange;
        t.duration = 0.15f;
        body.transitions.push_back(std::move(t));
    }
    animator.layers = {std::move(body)};
    w.add<MaterialAnimator>(model);
}

void setup_player_animator(Engine& engine, ecs::Entity model, const std::string& weaponClass)
{
    auto& w = engine.world();
    const auto handle = w.get<ModelRenderer>(model).model;
    const auto& models = engine.models();
    const auto& asset = models.get(handle);

    w.add<Pose>(model);
    auto& animator = w.add<Animator>(model);

    auto transition = [](std::string from, std::string to, std::string trigger, float duration, bool sync = false)
    {
        AnimationTransition t;
        t.sourceName = std::move(from);
        t.destinationName = std::move(to);
        t.trigger = std::move(trigger);
        t.type = duration > 0.0f ? PlayThenChange : Instant;
        t.duration = duration;
        t.syncTime = sync;
        return t;
    };
    auto _has = [&](const std::string& name) { return AnimationRef::from_name(handle, name, models).valid(); };
    auto locomotion = [](std::string_view n)
    { return n.starts_with("Wait") || n.starts_with("Walk") || n.starts_with("Run"); };

    AnimationLayer body;
    body.handler.currentAnimation = AnimationRef::from_name(handle, "Wait", models);

    for (const auto& clip : asset.animations)
        body.transitions.push_back(transition("*", clip.name, clip.name, 0.15f, locomotion(clip.name)));

    for (const auto& clip : asset.animations)
        if (clip.name.ends_with("_St"))
            if (const std::string loop = clip.name.substr(0, clip.name.size() - 3); _has(loop))
                body.transitions.push_back(transition(clip.name, loop, "", 0.05f));

    static const std::array<std::string, 1> upperBody{"spine1"};
    AnimationLayer throwLayer;
    throwLayer.layerMask.set_mask_hierarchy(handle, engine, upperBody);
    throwLayer.weight = throwLayer.targetWeight = 0.0f;

    const std::string hold = "ThrowHold_" + weaponClass;
    throwLayer.handler.currentAnimation = AnimationRef::from_name(handle, hold, models);
    throwLayer.transitions = {
        transition("*", hold, "hold", 0.1f),
        transition(hold, "ThrowBomb_" + weaponClass, "throw", 0.05f),
        transition(hold, "ThrowMiss_" + weaponClass, "cancel", 0.1f),
    };

    animator.layers = {std::move(body), std::move(throwLayer)};
    w.add<MaterialAnimator>(model);
}

void trigger_animation(ecs::World& w, ecs::Entity model, u32 layer, std::string trigger)
{
    if (auto* anim = w.try_get<Animator>(model); anim && layer < anim->layers.size())
        anim->layers[layer].queuedTriggers.push_back(std::move(trigger));
}
