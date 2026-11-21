#include "game/components/player.hpp"

#include <math/math.hpp>

#include "core/components/transform.hpp"
#include "debug/debug.hpp"
#include "game/game.hpp"
#include "game/components/map.hpp"
#include <graphics/components.hpp>
#include <scene/transform_system.hpp>

#include "game/components/paint.hpp"

namespace
{
    std::string pick_body_clip(const graphics::ModelCache& models, graphics::ModelHandle model, const Player& p)
    {
        var _has = [&](const std::string& n) { return AnimationRef::from_name(model, n, models).valid(); };
        const std::string& w = p.weaponClass;

        const float speed = math::length(p.moveInput);
        const std::string gait = speed < 0.1f ? "Wait" : speed < 0.7f ? "Walk" : "Run";

        std::string dir;
        if (speed >= 0.1f)
        {
            if (std::abs(p.moveInput.x) > std::abs(p.moveInput.y))
                dir = p.moveInput.x > 0.0f ? "Right" : "Left";
            else if (p.moveInput.y < 0.0f)
                dir = "Back";
        }

        const std::string action = p.shooting ? "Shoot" : "Hold";
        const std::string tries[] = {
            gait + dir + action + "_" + w,
            gait + dir + "Hold_" + w,
            gait + action + "_" + w,
            gait + "Hold_" + w,
            "Walk" + dir + action + "_" + w, // chargers have no run set
            gait,
        };
        for (const var& t : tries)
            if (_has(t))
                return t;
        return "Wait";
    }

    std::string jump_clip(const graphics::ModelCache& models, graphics::ModelHandle model, const Player& p,
                          const char* suffix)
    {
        const std::string name = (p.shooting ? "JumpShoot_" : "Jump_") + p.weaponClass + "00" + suffix;
        return AnimationRef::from_name(model, name, models).valid() ? name : std::string("Jump00") + suffix;
    }
} // namespace

void update_player(Engine& engine, SplatGame& game, float deltaTime)
{
    // camera updating
    engine.world().view<scene::Transform, PlayerCamera>().each(
        [&](ecs::Entity e, scene::Transform& wt, PlayerCamera& _cam)
        { 
            if (engine.world().contains<FreeCam>(e))
                return;


            if (engine.input().is_mouse_captured())
            {
                float angle = engine.input().mouse_delta().x;
                angle += engine.actions().axis2(engine.actions().find("look")).x;
                _cam.angle -= (angle * 3.14) * deltaTime * _cam.angleSensitivity;

                float yV = engine.input().mouse_delta().y;
                yV += engine.actions().axis2(engine.actions().find("look")).y;
                _cam.yValue += (yV * _cam.ySensitivity) * deltaTime;
                _cam.yValue = std::clamp(_cam.yValue, 0.f, 1.f);
            }

            var playerEntity = engine.world().view<Player>().first();
            var playerPosition = engine.world().get<scene::Transform>(playerEntity).position;

            var offset = math::vec3{};

            offset.x = std::sin(_cam.angle);
            offset.z = std::cos(_cam.angle);

            offset *= math::lerp(_cam.centerRadius, _cam.edgeRadius, math::abs(_cam.yValue - 0.5f) * 2);

            offset.y += (_cam.yValue * _cam.yScale);

            offset += math::vec3{0, _cam.yValue, 0};
            wt.position = playerPosition + offset;
            wt.look_at( playerPosition + math::vec3{0, _cam.yLookOffset, 0} );
    });

    // basic player controller
    engine.world().view<Weapon>().each(
        [&](ecs::Entity e, Weapon& w)
        {
            var& particleSys = engine.world().get<fx::ParticleEmitter>(w.paintEmitter);
            particleSys.size = w.particleSize;
            particleSys.collisionRadius = w.particleSize * 0.5f;
            particleSys.drag = 0.0f;

            var& inkEmitter = engine.world().get<InkEmitter>(w.paintEmitter);
            inkEmitter.splatSize = w.inkPaintSize;
        });

    // basic player controller
    engine.world().view<scene::Transform, Player, physics::CharacterController>().each(
        [&](ecs::Entity e, scene::Transform& wt, Player& p, physics::CharacterController& cc)
        {
            var& weapon = engine.world().get<Weapon>(p.weapon);
            const var& models = engine.models();
            const var modelHandle = engine.world().get<ModelRenderer>(p.model).model;

            const bool swimHeld = engine.actions().down(engine.actions().find("swim"));
            const bool shootHeld = engine.actions().down(engine.actions().find("shoot"));
            p.shooting = shootHeld && !swimHeld;

            var request = [&](const std::string& clip)
            { trigger_animation(engine.world(), p.model, PlayerAnim::Body, clip); };
            var* animator = engine.world().try_get<Animator>(p.model);

            // one-shot events first; they make the layer busy so locomotion waits for them
            if (swimHeld != p.swimming)
            {
                p.swimming = swimHeld;
                request(swimHeld ? "ToSquid" : "ToHuman");
            }
            else if (cc.grounded != p.wasGrounded)
                request(jump_clip(models, modelHandle, p, cc.grounded ? "_Ed" : "_St"));
            else if (animator && !p.swimming && cc.grounded && !animator->layers[PlayerAnim::Body].busy(models))
                request(pick_body_clip(models, modelHandle, p));

            p.wasGrounded = cc.grounded;

            if (p.shooting)
                weapon.shoot(engine, game, e);
        });
}

void update_player_movement(Engine& engine, float dt)
{
    var& w = engine.world();
    var cameraEntity = w.view<PlayerCamera>().first();
    const bool hasControl = cameraEntity != ecs::null_entity && !w.contains<FreeCam>(cameraEntity);


    w.view<scene::Transform, Player, physics::CharacterController>().each(
        [&](ecs::Entity e, scene::Transform& wt, Player& p, physics::CharacterController& cc)
        {

            const var& probe = w.get<fx::PaintProbe>(e);
            const int team = w.get<InkEmitter>(w.get<Weapon>(p.weapon).paintEmitter).color;
            const bool inOwnInk = probe.result.team == team;
            const bool inEnemyInk = probe.result.team >= 0 && !inOwnInk;

            float speed = p.moveSpeed;
            if (p.swimming)
                speed *= inOwnInk ? 1.6f : 0.4f;
            else if (inEnemyInk)
                speed *= 0.5f;

            var move = math::vec3{};
            if (hasControl) {
                var camForward = w.get<scene::Transform>(cameraEntity).forward();
                camForward.y = 0;
                camForward = math::normalize(camForward);
                wt.rotation = math::look_rotation(camForward, math::vec3{0, 1, 0});

                const var moveAxis = engine.actions().axis2(engine.actions().find("move"));
                move = wt.forward() * moveAxis.y + -wt.right() * moveAxis.x;
                if (math::dot(move, move) > 1.0f)
                    move = math::normalize(move); // only clamp, so half-tilted sticks stay half speed

                p.moveInput = moveAxis;
            }

            if (false)
            {
                // movement debugging
                move = wt.forward();
                p.moveInput = {0, 1};

                if (wt.position.z > 20)
                    wt.position.z = -20;
            }

            if (cc.grounded)
            {
                p.verticalVelocity = -1.0f; // small push into the ground keeps slopes grounded
                if (engine.actions().pressed(engine.actions().find("jump")))
                    p.verticalVelocity = p.jumpSpeed;
            }
            else
            {
                if (cc.hitCeiling && p.verticalVelocity > 0.0f)
                    p.verticalVelocity = 0.0f;
                p.verticalVelocity -= p.gravity * dt;
            }

            const math::vec3 vel = move * speed + math::vec3{0, p.verticalVelocity, 0};
            engine.physics().move_character(w, e, vel * dt);
        });
}

void Weapon::shoot(Engine& engine, SplatGame& game, ecs::Entity& p) {

    if (engine.time() - lastShootTime < shootCooldown)
        return;
    lastShootTime = engine.time();

    var player = engine.world().get<Player>(p);
    var model = engine.world().get<ModelRenderer>(player.model);

    var shootBone = scene::find_node(engine.models(), model.model, "weapon");
    var boneTransform = scene::node_world_matrix(engine.world(), engine.models(), player.model, shootBone);

    var boneRot = math::rotation(boneTransform);
    var bonePos = math::position(boneTransform);

    var fwd = math::rotate(boneRot, math::vec3{-1, 0, 0});
    var playerForward = math::normalize(fwd);

    var shootPos = bonePos + playerForward * 2.f;
    var shootVel = playerForward * particleSpeed;
    float spread = 2.5f;
    math::vec4 color = math::vec4{1, 1, 1, 1} * 0.8f;

    var& particleSys = engine.world().get<fx::ParticleEmitter>(paintEmitter);
    //particleSys.gravity = {0, 0.0f, 0, 0};
    particleSys.drag = 0.0f;
    particleSys.lifetimeLoss = 1.0f;
    game.particles->emit(particleSys, shootPos, shootVel, spread, shootCount, color);
}

void setup_player_animator(Engine& engine, ecs::Entity model, const std::string& weaponClass)
{
    var& w = engine.world();
    const var handle = w.get<ModelRenderer>(model).model;
    const var& models = engine.models();
    const var& asset = models.get(handle);

    w.add<Pose>(model);
    var& animator = w.add<Animator>(model);

    var transition = [](std::string from, std::string to, std::string trigger, float duration, bool sync = false)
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
    var _has = [&](const std::string& name) { return AnimationRef::from_name(handle, name, models).valid(); };
    var locomotion = [](std::string_view n)
    { return n.starts_with("Wait") || n.starts_with("Walk") || n.starts_with("Run"); };

    AnimationLayer body;
    body.handler.currentAnimation = AnimationRef::from_name(handle, "Wait", models);

    // every clip can be requested by name; locomotion swaps keep the stride phase
    for (const var& clip : asset.animations)
        body.transitions.push_back(transition("*", clip.name, clip.name, 0.15f, locomotion(clip.name)));

    // X_St plays into X by itself (jumps, win poses, inkstrike)
    for (const var& clip : asset.animations)
        if (clip.name.ends_with("_St"))
            if (const std::string loop = clip.name.substr(0, clip.name.size() - 3); _has(loop))
                body.transitions.push_back(transition(clip.name, loop, "", 0.05f));

    // sub throws have no legs, so they go on the upper body over locomotion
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
}

void trigger_animation(ecs::World& w, ecs::Entity model, u32 layer, std::string trigger)
{
    if (var* anim = w.try_get<Animator>(model); anim && layer < anim->layers.size())
        anim->layers[layer].queuedTriggers.push_back(std::move(trigger));
}
