#include "game/components/player.hpp"

#include <math/math.hpp>

#include <graphics/components.hpp>
#include <scene/transform_system.hpp>
#include "core/components/transform.hpp"
#include "debug/debug.hpp"
#include "game/components/map.hpp"
#include "game/game.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include "game/components/paint.hpp"
#include "game/weapon_params.hpp"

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

    struct AimRay
    {
        math::vec3 origin, dir, target;
    };

    AimRay camera_aim(Engine& engine, ecs::Entity player, float range)
    {
        var& w = engine.world();
        const var& ct = w.get<scene::Transform>(w.view<PlayerCamera>().first());
        const var dir = -ct.forward();
        const var playerPos = w.get<scene::Transform>(player).position;

        // start the ray level with the player so walls behind them don't block the shot
        const float skip = std::max(0.f, math::dot(playerPos - ct.position, dir));
        const var origin = ct.position + dir * skip;

        physics::CastFilter filter;
        filter.ignore = player;
        if (var hit = engine.physics().raycast(w, origin, dir, range, filter))
            return {origin, dir, hit->point};
        return {origin, dir, origin + dir * range};
    }
} // namespace

void apply_player_aim(Engine& engine, float dt)
{
    var& w = engine.world();
    const var& models = engine.models();

    w.view<scene::Transform, Player>().each(
        [&](ecs::Entity e, scene::Transform& wt, Player& p)
        {
            var* pose = w.try_get<Pose>(p.model);
            if (!pose || pose->local.empty())
                return;

            const float target = p.strafing && !p.swimming ? 1.f : 0.f;
            p.aimWeight = math::lerp(p.aimWeight, target, 1.f - std::exp(-p.aimBlendSpeed * dt));
            if (p.aimWeight < 0.001f)
                return;

            const var aim = camera_aim(engine, e, w.get<Weapon>(p.weapon).aimRange);
            const var shoulder = wt.position + math::vec3{0, p.aimShoulderHeight, 0};
            const var toTarget = math::normalize(aim.target - shoulder);
            const float pitch = std::asin(math::clamp(-toTarget.y, -1.f, 1.f)) + math::radians(p.aimPitchBias);

            const var& asset = models.get(w.get<ModelRenderer>(p.model).model);
            for (size_t i = 0; i < pose->local.size(); ++i)
            {
                var& n = pose->local[i];
                const int parent = asset.nodes[i].parent;

                for (const var& [ name, share ] : p.aimBones)
                    if (asset.nodes[i].name == name)
                    {
                        // pitch around the model's side axis, expressed in the parent bone's space
                        const var parentRot =
                            parent < 0 ? math::quat::identity() : math::rotation(pose->nodeWorld[parent]);
                        const var axis = math::rotate(math::conjugate(parentRot), math::vec3{1, 0, 0});
                        n.r = math::normalize(math::angle_axis(pitch * share * p.aimWeight, axis) * n.r);
                    }

                const math::mat4 local = math::translate(n.t) * math::to_mat4(n.r) * math::scale(n.s);
                pose->nodeWorld[i] = parent < 0 ? local : pose->nodeWorld[size_t(parent)] * local;
            }
        });
}

void apply_player_hair(Engine& engine, float dt)
{
    var& w = engine.world();
    const var& models = engine.models();
    w.view<scene::Transform, Player>().each(
        [&](ecs::Entity, scene::Transform& wt, Player& p)
        {
            var& hair = p.hair;
            var* pose = w.try_get<Pose>(p.model);
            if (!pose || !hair.enabled || p.squidShown)
            {
                for (var& c : hair.chains)
                    c.initialized = false;
                return;
            }
            const var& asset = models.get(w.get<ModelRenderer>(p.model).model);

            const var rebuild = [&]
            {
                for (size_t i = 0; i < pose->local.size(); ++i)
                {
                    const var& n = pose->local[i];
                    const int parent = asset.nodes[i].parent;
                    const math::mat4 local = math::translate(n.t) * math::to_mat4(n.r) * math::scale(n.s);
                    pose->nodeWorld[i] = parent < 0 ? local : pose->nodeWorld[size_t(parent)] * local;
                }
            };
            const var at = [&](int i)
            { return math::transform_point(pose->nodeWorld[size_t(i)], math::vec3{0, 0, 0}); };

            const math::mat4 toWorld = wt.matrix() * w.get<scene::Transform>(p.model).matrix();
            const math::mat4 toModel = math::inverse(toWorld);

            const char* sides[2] = {"_L", "_R"};
            for (int s = 0; s < 2; ++s)
            {
                var& c = hair.chains[size_t(s)];
                if (c.nodes[0] < 0)
                    for (int k = 0; k < 4; ++k)
                        for (size_t i = 0; i < asset.nodes.size(); ++i)
                            if (asset.nodes[i].name == "Hair" + std::to_string(k + 1) + sides[s])
                                c.nodes[size_t(k)] = int(i);
                if (c.nodes[3] < 0)
                    continue;

                std::array<math::vec3, 4> anim;
                std::array<float, 4> len{};
                for (int k = 0; k < 4; ++k)
                    anim[size_t(k)] = math::transform_point(toWorld, at(c.nodes[size_t(k)]));
                for (int k = 1; k < 4; ++k)
                    len[size_t(k)] = math::length(anim[size_t(k)] - anim[size_t(k - 1)]);

                if (!c.initialized || math::length(c.pos[0] - anim[0]) > hair.teleportDistance)
                {
                    c.pos = anim;
                    c.prev = anim;
                    c.initialized = true;
                }

                float remaining = std::min(dt, 0.25f);
                while (remaining > 1e-5f)
                {
                    const float h = std::min(remaining, hair.maxStep);
                    remaining -= h;
                    const float keep = std::pow(hair.damping, h * 60.0f);
                    const float pull = 1.0f - std::exp(-hair.stiffness * h);

                    c.pos[0] = anim[0];
                    c.prev[0] = anim[0];
                    for (size_t k = 1; k < 4; ++k)
                    {
                        const math::vec3 v = (c.pos[k] - c.prev[k]) * keep;
                        c.prev[k] = c.pos[k];
                        c.pos[k] = c.pos[k] + v + math::vec3{0, -hair.gravity * h * h, 0};
                        c.pos[k] = c.pos[k] + (anim[k] - c.pos[k]) * pull;
                    }
                    for (size_t k = 1; k < 4; ++k)
                    {
                        const math::vec3 d = c.pos[k] - c.pos[k - 1];
                        const float l = math::length(d);
                        if (l > 1e-5f)
                            c.pos[k] = c.pos[k - 1] + d * (len[k] / l);
                    }
                }

                for (size_t k = 0; k < 3; ++k)
                {
                    const int node = c.nodes[k];
                    const math::vec3 from = at(node);
                    const math::vec3 cur = at(c.nodes[k + 1]) - from;
                    const math::vec3 want = math::transform_point(toModel, c.pos[k + 1]) - from;
                    if (math::length(cur) < 1e-5f || math::length(want) < 1e-5f)
                        continue;

                    const math::quat delta = math::from_to(math::normalize(cur), math::normalize(want));
                    const int parent = asset.nodes[size_t(node)].parent;
                    const math::quat parentRot =
                        parent < 0 ? math::quat::identity() : math::rotation(pose->nodeWorld[size_t(parent)]);
                    var& n = pose->local[size_t(node)];
                    n.r = math::normalize(math::conjugate(parentRot) * delta * parentRot * n.r);
                    rebuild();
                }
            }
        });
}

void setup_squid_animator(Engine& engine, ecs::Entity model)
{
    var& w = engine.world();
    const var handle = w.get<ModelRenderer>(model).model;
    const var& models = engine.models();

    w.add<Pose>(model);
    var& animator = w.add<Animator>(model);

    AnimationLayer body;
    body.handler.currentAnimation = AnimationRef::from_name(handle, "Sqd_Wait", models);
    for (const var& clip : models.get(handle).animations)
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
}

// body and its gear swap with the squid; the squid itself hides while submerged in own ink
void update_player_visibility(ecs::World& w, const Player& p, bool submerged)
{
    const bool body = !p.squidShown;
    const bool useHlf = body && p.transforming && p.useHlfForTransitions && p.hlf != ecs::null_entity;

    w.get<ModelRenderer>(p.model).visible = body && !useHlf;
    for (ecs::Entity part : p.outfit)
        if (var* mr = w.try_get<ModelRenderer>(part))
            mr->visible = body;
    if (var* hm = w.try_get<ModelRenderer>(p.hlf))
        hm->visible = useHlf;

    if (var* sq = w.try_get<ModelRenderer>(p.squid))
        sq->visible = p.squidShown && !submerged;
}

static float sample_curve(const std::vector<CameraCurvePoint>& curve, float pitch)
{
    if (curve.empty())
        return 0.f;
    if (pitch <= curve.front().pitch)
        return curve.front().distance;
    for (size_t i = 1; i < curve.size(); ++i)
        if (pitch <= curve[i].pitch)
        {
            const float t = (pitch - curve[i - 1].pitch) / (curve[i].pitch - curve[i - 1].pitch);
            return math::lerp(curve[i - 1].distance, curve[i].distance, t);
        }
    return curve.back().distance;
}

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
                const var stick = engine.actions().axis2(engine.actions().find("look"));
                const var mouse = engine.input().mouse_delta();
                const float pitchRange = math::radians(_cam.pitchDown - _cam.pitchUp);

                // stick is a rate, mouse is already a distance
                const float yaw = stick.x * _cam.sensitivity * deltaTime + mouse.x * _cam.sensitivity * _cam.mouseScale;
                const float pitch =
                    stick.y * _cam.sensitivity * deltaTime + mouse.y * _cam.sensitivity * _cam.mouseScale;

                _cam.angle -= yaw;
                _cam.yValue = std::clamp(_cam.yValue + pitch / pitchRange, 0.f, 1.f);
            }

            const var* target = engine.world().try_get<scene::Transform>(_cam.player);
            if (!target)
                return;
            const var playerEntity = _cam.player;
            const var playerPosition = target->position;
            const float pitchDeg = math::lerp(_cam.pitchUp, _cam.pitchDown, _cam.yValue);
            const float pitch = math::radians(pitchDeg);
            float dist = sample_curve(_cam.distanceCurve, pitchDeg) * _cam.distanceScale;

            const math::vec3 flatForward{-std::sin(_cam.angle), 0.f, -std::cos(_cam.angle)};
            var pivot = playerPosition + math::vec3{0, _cam.pivotHeight, 0} + flatForward * _cam.lookAhead;

            var dir = math::vec3{-std::sin(_cam.angle) * std::cos(pitch), -std::sin(pitch),
                                 -std::cos(_cam.angle) * std::cos(pitch)};

            wt.rotation = math::look_rotation(dir, math::vec3{0, 1, 0});

            // cast from the head, not the look-ahead pivot, which can sit inside a wall you're facing
            const var head = playerPosition + math::vec3{0, _cam.pivotHeight, 0};
            const var desired = pivot - dir * dist;
            const var toCam = desired - head;
            const float fullLen = math::length(toCam);

            physics::CastFilter filter;
            filter.ignore = playerEntity;
            filter.mask = _cam.collisionMask;
            float wanted = 1.f; // fraction of the way from head to the desired spot
            if (fullLen > 1e-4f)
                if (var hit = engine.physics().sphere_cast(engine.world(), head, _cam.collisionRadius, toCam / fullLen,
                                                           fullLen, filter))
                    wanted = std::max(0.f, hit->distance / fullLen);

            // snap in, ease out
            if (_cam.currentDist < 0.f || wanted < _cam.currentDist)
                _cam.currentDist = wanted;
            else
                _cam.currentDist =
                    math::lerp(_cam.currentDist, wanted, 1.f - std::exp(-_cam.returnSharpness * deltaTime));

            wt.position = head + toCam * _cam.currentDist;
        });

    // basic player controller
    engine.world().view<Weapon>().each(
        [&](ecs::Entity e, Weapon& w)
        {
            var& particleSys = engine.world().get<fx::ParticleEmitter>(w.paintEmitter);
            particleSys.size = w.particleSize;
            particleSys.collisionRadius = w.particleSize * 0.5f;
            particleSys.drag = w.particleDrag;
            particleSys.gravity = {0.0f, w.particleGravity, 0.0f, 0.0f};
            particleSys.gravityDelay = w.straightTime;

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
                cc.mask = swimHeld ? L_Ground : L_Ground | L_Grate;
                request(swimHeld ? "ToSquid" : "ToHuman");
                p.toSquidTimer = 0.0f;
                p.transforming = true;
                if (!swimHeld)
                    p.squidShown = false;
            }
            else if (cc.grounded != p.wasGrounded)
                request(jump_clip(models, modelHandle, p, cc.grounded ? "_Ed" : "_St"));
            else if (animator && !p.swimming && !animator->layers[PlayerAnim::Body].busy(models))
                request(cc.grounded ? pick_body_clip(models, modelHandle, p) : jump_clip(models, modelHandle, p, ""));

            if (p.transforming)
            {
                p.toSquidTimer += deltaTime;
                const bool clipDone =
                    p.toSquidTimer > 0.05f && animator && !animator->layers[PlayerAnim::Body].busy(models);
                const float maxTime = p.swimming ? p.toSquidMaxTime : p.toHumanMaxTime;
                if (clipDone || p.toSquidTimer >= maxTime)
                {
                    p.transforming = false;
                    if (p.swimming)
                    {
                        p.squidShown = true;
                        trigger_animation(engine.world(), p.squid, 0, "Sqd_Wait");
                    }
                }
            }

            if (var* sa = engine.world().try_get<Animator>(p.squid); sa && p.squidShown)
            {
                const var& layer = sa->layers[0];
                std::string want;
                if (cc.grounded != p.wasGrounded)
                    want = cc.grounded ? "Sqd_Jump_Ed" : "Sqd_Jump_St";
                else if (!layer.busy(engine.models()))
                    want = !cc.grounded ? "Sqd_Jump" : (math::length(p.moveInput) > 0.1f ? "Sqd_Walk" : "Sqd_Wait");
                if (!want.empty() && layer.target_clip(engine.models()) != want)
                    trigger_animation(engine.world(), p.squid, 0, want);
            }

            if (var* st = engine.world().try_get<scene::Transform>(p.squid))
            {
                math::quat target = math::quat::identity();
                if (p.climbing && p.squidShown)
                {
                    const var n = math::normalize(math::rotate(math::conjugate(wt.rotation), p.wallNormal));
                    target = math::from_to(math::vec3{0, 1, 0}, n);
                }
                st->rotation = math::nlerp(st->rotation, target, 1.f - std::exp(-p.squidTiltSharpness * deltaTime));
            }

            const var& probe = engine.world().get<fx::PaintProbe>(e);
            const int team = engine.world().get<InkEmitter>(weapon.paintEmitter).color;
            const bool submerged = p.swimming && (p.climbing || (cc.grounded && probe.result.team == team));
            update_player_visibility(engine.world(), p, submerged);

            p.wasGrounded = cc.grounded;
        });
}

void update_player_weapons(Engine& engine, SplatGame& game, float dt)
{
    engine.world().view<Player>().each(
        [&](ecs::Entity e, Player& p)
        {
            var* weapon = engine.world().try_get<Weapon>(p.weapon);
            if (!weapon)
                return;
            const bool held = p.shooting;
            const bool moving = math::length(p.moveInput) > 0.1f;

            if (weapon->type == "Charge")
            {
                if (p.swimming)
                    weapon->chargeTime = 0.0f;
                else if (held)
                    weapon->chargeTime += dt;
                else if (weapon->wasHeld)
                {
                    weapon->fire_charge(engine, game, e);
                    weapon->chargeTime = 0.0f;
                }
            }
            else if (weapon->type == "Roller")
            {
                if (held && !weapon->wasHeld)
                    weapon->roller_flick(engine, game, e);
                else if (held && moving)
                    weapon->roller_roll(engine, game, e);
            }
            else if (held)
                weapon->shoot(engine, game, e);

            if (weapon->type == "Charge")
                p.moveSpeed = held ? p.runSpeed * weapon->chargeMoveScale : p.runSpeed;
            else if (weapon->type == "Roller")
                p.moveSpeed = held && moving ? weapon->fireMoveSpeed : p.runSpeed;
            else
                p.moveSpeed = held ? weapon->fireMoveSpeed : p.runSpeed;

            weapon->wasHeld = held;
        });
}

void update_player_materials(Engine& engine, SplatGame& game)
{
    var& w = engine.world();
    var& r = engine.renderer();
    w.view<Player, fx::PaintProbe>().each(
        [&](ecs::Entity, Player& p, fx::PaintProbe& probe)
        {
            const int team = w.get<InkEmitter>(w.get<Weapon>(p.weapon).paintEmitter).color;
            const math::vec4 tc = game.paint->paintColors[team];
            const int enemy = team == 0 ? 1 : 0;
            p.stainColor = game.paint->paintColors[enemy];

            math::vec4 indirect{0, 0, 0, 0};
            if (probe.result.hit && probe.result.team >= 0)
            {
                const math::vec4 c = game.paint->paintColors[probe.result.team];
                indirect = {c.x, c.y, c.z, probe.result.coverage};
            }

            std::vector<ecs::Entity> parts = p.outfit;
            parts.push_back(p.model);
            if (p.squid != ecs::null_entity)
                parts.push_back(p.squid);

            if (p.hlf != ecs::null_entity)
                parts.push_back(p.hlf);

            for (ecs::Entity e : parts)
            {
                const ModelRenderer* mr = w.try_get<ModelRenderer>(e);
                if (!mr)
                    continue;
                for (graphics::MaterialHandle m : mr->overrides)
                {
                    if (m == graphics::invalid_material)
                        continue;
                    r.set_material_param(m, "team_color", math::vec3{tc.x, tc.y, tc.z});
                    r.set_material_param(m, "paint_indirect_color", indirect);
                    r.set_material_param(m, "use_chara_ambient", 1);
                    r.set_material_param(m, "eye_color", p.eyeColor);
                    r.set_material_param(m, "two_color_complement_color",
                                         math::vec3{p.stainColor.x, p.stainColor.y, p.stainColor.z});
                    r.set_material_param(m, "two_color_complement_paint_intensity", p.stainAmount);
                }
            }
        });
}

void update_player_stain(Engine& engine, float dt)
{
    engine.world().view<Player>().each(
        [&](ecs::Entity, Player& p)
        {
            if (p.stainAmount > 0.0f && p.stainFadeTime > 0.0f)
                p.stainAmount = std::max(0.0f, p.stainAmount - dt / p.stainFadeTime);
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
            if (wt.position.y < -100)
            {
                // todo: kill player
                wt.position.y = 100;
            }


            const var& probe = w.get<fx::PaintProbe>(e);
            const int team = w.get<InkEmitter>(w.get<Weapon>(p.weapon).paintEmitter).color;
            const bool inOwnInk = probe.result.team == team;
            const bool inEnemyInk = probe.result.team >= 0 && !inOwnInk;

            var move = math::vec3{};
            var camForward = -wt.forward();
            math::vec2 moveAxis{};
            if (hasControl)
            {
                camForward = -w.get<scene::Transform>(cameraEntity).forward();
                camForward.y = 0;
                camForward = math::normalize(camForward);
                const var camRight =
                    math::rotate(math::look_rotation(camForward, math::vec3{0, 1, 0}), math::vec3{1, 0, 0});

                moveAxis = engine.actions().axis2(engine.actions().find("move"));
                move = camForward * moveAxis.y + camRight * moveAxis.x;
                if (math::dot(move, move) > 1.0f)
                    move = math::normalize(move); // only clamp, so half-tilted sticks stay half speed
            }
            const float moveAmount = math::length(move);

            p.strafeTimer = p.shooting ? p.strafeLinger : std::max(0.f, p.strafeTimer - dt);
            p.strafing = hasControl && (p.shooting || p.strafeTimer > 0.f);

            p.sinceGrounded = cc.grounded ? 0.f : p.sinceGrounded + dt;
            p.sinceJumpPressed =
                engine.actions().pressed(engine.actions().find("jump")) ? 0.f : p.sinceJumpPressed + dt;
            p.climbCooldown = std::max(0.f, p.climbCooldown - dt);
            const bool jumpQueued = p.sinceJumpPressed <= p.jumpBuffer;

            // model faces +Z, look_rotation aims -Z, so flip
            var turn_to = [&](math::vec3 dir, float sharpness)
            {
                const var target = math::look_rotation(-dir, math::vec3{0, 1, 0});
                wt.rotation = math::slerp(wt.rotation, target, 1.f - std::exp(-sharpness * dt));
            };

            // wall check, where we're heading or into the wall we're on
            const var wallDir = p.climbing ? -p.wallNormal : moveAmount > 0.05f ? move / moveAmount : wt.forward();
            const var chest = wt.position + math::vec3{0, p.wallProbeHeight, 0};
            const var wallHit =
                engine.physics().raycast(w, chest, wallDir, p.wallProbeDistance, {.mask = cc.mask, .ignore = e});

            bool wallInk = false;
            if (var* wp = w.try_get<fx::PaintProbe>(p.wallProbe))
            {
                w.get<scene::Transform>(p.wallProbe).position = chest;
                wp->direction = wallDir;
                wp->distance = p.wallProbeDistance;
                wallInk = wp->result.team == team;
            }

            // same slope limit the controller uses, so climbing hands off right where walking takes over
            const float walkableY = std::cos(math::radians(cc.maxSlopeDeg));
            const bool onInkedWall = p.swimming && wallHit && wallInk;
            const bool wasClimbing = p.climbing;

            if (p.climbing)
            {
                if (!onInkedWall)
                    p.climbing = false;
                else
                {
                    p.wallNormal = math::normalize(
                        math::lerp(p.wallNormal, wallHit->normal, 1.f - std::exp(-p.wallNormalSharpness * dt)));
                    if (p.wallNormal.y >= walkableY || p.wallNormal.y < -0.7f)
                        p.climbing = false; // curved over onto walkable ground
                    else if (cc.grounded && math::dot(move, -p.wallNormal) < 0.f)
                        p.climbing = false; // climbed back down
                }
            }
            else if (onInkedWall && p.climbCooldown <= 0.f && wallHit->normal.y < walkableY - 0.05f &&
                     wallHit->normal.y > -0.7f && math::dot(move, -wallHit->normal) > 0.3f)
            {
                p.climbing = true;
                p.wallNormal = wallHit->normal;
            }

            // speed target from what we're standing in, held through the air
            float targetSpeed = p.moveSpeed;
            if (p.climbing)
                targetSpeed *= p.climbSpeedScale;
            else if (p.swimming)
                targetSpeed *= inOwnInk ? 1.6f : 0.4f;
            else if (inEnemyInk)
                targetSpeed *= 0.5f;

            if (cc.grounded || p.climbing)
                p.takeoffSpeed = targetSpeed;
            else
                targetSpeed = p.takeoffSpeed;
            p.currentSpeed = math::lerp(p.currentSpeed, targetSpeed, 1.f - std::exp(-p.speedSharpness * dt));

            bool wallJump = false;
            if (p.climbing)
            {
                const var n = p.wallNormal;
                const var wallUp = math::normalize(math::vec3{0, 1, 0} - n * n.y);
                const float intoWall = math::dot(move, -n);
                const var along = move + n * intoWall;

                var vel = wallUp * (intoWall * p.currentSpeed) + along * p.currentSpeed - n * p.wallStick;
                if (moveAmount < 0.05f)
                    vel -= wallUp * p.wallSlideSpeed;

                const var face = math::vec3{-n.x, 0, -n.z};
                if (math::length(face) > 0.3f)
                    turn_to(math::normalize(face), p.turnSharpness);
                p.moveInput = {0, moveAmount};

                if (!jumpQueued)
                {
                    p.verticalVelocity = 0.f;
                    engine.physics().move_character(w, e, vel * dt);
                    return;
                }
                p.climbing = false;
                p.climbCooldown = p.wallJumpCooldown;
                wallJump = true;
            }
            else if (wasClimbing && !wallHit)
            {
                // lost the wall at a ledge, find its top and hop just high enough to land on it
                const var flat = math::vec3{-p.wallNormal.x, 0, -p.wallNormal.z};
                if (math::length(flat) > 0.3f)
                {
                    const float radius = w.get<physics::Collider>(e).capsule.radius;
                    const var from =
                        chest + math::normalize(flat) * (radius + 1.f) + math::vec3{0, p.ledgeSearchHeight, 0};
                    const var top = engine.physics().raycast(
                        w, from, {0, -1, 0}, p.ledgeSearchHeight + p.wallProbeHeight, {.mask = cc.mask, .ignore = e});
                    if (top && top->normal.y >= walkableY)
                    {
                        const float rise = std::max(0.f, top->point.y - wt.position.y) + p.ledgeClearance;
                        p.verticalVelocity = std::sqrt(2.f * p.gravity * rise);
                    }
                }
            }

            if (p.strafing)
            {
                turn_to(camForward, p.strafeTurnSharpness);
                p.moveInput = moveAxis;
            }
            else
            {
                if (moveAmount > 0.05f)
                    turn_to(move / moveAmount, p.turnSharpness);
                p.moveInput = {0, moveAmount};
            }

            if (cc.grounded && p.verticalVelocity <= 0.f)
                p.verticalVelocity = -1.0f; // small push into the ground keeps slopes grounded
            else if (!cc.grounded)
            {
                if (cc.hitCeiling && p.verticalVelocity > 0.0f)
                    p.verticalVelocity = 0.0f;
                p.verticalVelocity -= p.gravity * dt;
            }

            // jump after gravity so the grounded reset can't eat it
            const bool canJump = p.sinceGrounded <= p.coyoteTime && p.verticalVelocity <= 0.f;
            if (wallJump || (jumpQueued && canJump))
            {
                p.verticalVelocity = p.jumpSpeed;
                p.sinceJumpPressed = p.sinceGrounded = 1e3f;
            }

            const math::vec3 vel = move * p.currentSpeed + math::vec3{0, p.verticalVelocity, 0};
            engine.physics().move_character(w, e, vel * dt);
        });
}

bool Weapon::muzzle(Engine& engine, ecs::Entity& p, math::vec3& pos, math::vec3& dir) const
{
    var& w = engine.world();
    const var& player = w.get<Player>(p);
    const var& model = w.get<ModelRenderer>(player.model);

    const u32 shootBone = scene::find_node(engine.models(), model.model, "weapon");
    const var* pose = w.try_get<Pose>(player.model);
    const math::mat4 modelWorld = w.get<scene::Transform>(p).matrix() * w.get<scene::Transform>(player.model).matrix();
    const math::mat4 bone =
        pose && shootBone < pose->nodeWorld.size() ? pose->nodeWorld[shootBone] : math::mat4::identity();
    pos = math::position(modelWorld * bone);

    const var aim = camera_aim(engine, p, aimRange);
    dir = aim.target - pos;
    dir = math::length(dir) > 2.f ? math::normalize(dir) : aim.dir;
    return true;
}

bool Weapon::paint_ray(Engine& engine, SplatGame& game, math::vec3 from, math::vec3 dir, float dist, float size,
                       math::vec3 stampDir, float* hitDistance) const
{
    var& w = engine.world();
    physics::CastFilter filter;
    filter.mask = L_Ground;
    const var hit = engine.physics().raycast(w, from, dir, dist, filter);
    if (!hit)
        return false;
    if (hitDistance)
        *hitDistance = hit->distance;

    const InkEmitter* ink = w.try_get<InkEmitter>(paintEmitter);
    if (!ink)
        return true;
    if (fx::PaintableObject* target = game.paint->resolvePaintable(hit->entity))
    {
        const int stamp = ink->stamps.empty() ? -1 : ink->stamps[size_t(std::rand()) % ink->stamps.size()];
        game.paint->apply_paint(*target, hit->point, hit->normal, ink->color, size, stamp, stampDir, ink->heightRange);
    }
    return true;
}

void Weapon::emit_shot(Engine& engine, SplatGame& game, ecs::Entity& p, float speed, float spreadDeg, int count,
                       float life)
{
    math::vec3 pos, dir;
    muzzle(engine, p, pos, dir);

    var& particleSys = engine.world().get<fx::ParticleEmitter>(paintEmitter);
    particleSys.lifetimeLoss = 1.0f;
    particleSys.lifetime = life;
    particleSys.lifetimeJitter = 0.25f;
    const float spread = speed * std::tan(math::radians(std::clamp(spreadDeg, 0.0f, 80.0f)));
    game.particles->emit(particleSys, pos + dir * gWeaponScale.muzzleOffset, dir * speed, spread, count,
                         math::vec4{1, 1, 1, 1} * 0.8f);
}

void Weapon::shoot(Engine& engine, SplatGame& game, ecs::Entity& p)
{
    if (engine.time() - lastShootTime < shootCooldown)
        return;
    lastShootTime = engine.time();
    const var& player = engine.world().get<Player>(p);
    emit_shot(engine, game, p, particleSpeed, player.wasGrounded ? spreadDeg : spreadJumpDeg, shootCount, lifetime);
}

void Weapon::fire_charge(Engine& engine, SplatGame& game, ecs::Entity& p)
{
    const float span = std::max(chargeMaxTime - chargeMinTime, 1e-3f);
    const float t = std::clamp((chargeTime - chargeMinTime) / span, 0.0f, 1.0f);
    const float range = t >= 1.0f ? chargeRangeFull : math::lerp(chargeRangeMin, chargeRangeMax, t);

    math::vec3 pos, dir;
    muzzle(engine, p, pos, dir);
    const math::vec3 down{0, -1, 0};

    float travelled = range;
    const bool hitWall = paint_ray(engine, game, pos, dir, range, inkPaintSize, dir, &travelled);

    const float spacing = std::max(chargeTrailSpacing, 1.0f);
    for (float d = spacing; d < travelled; d += spacing)
        paint_ray(engine, game, pos + dir * d, down, paintRayDepth, chargeTrailSize, dir);

    if (!hitWall)
        paint_ray(engine, game, pos + dir * range, down, paintRayDepth, inkPaintSize, dir);
}

void Weapon::roller_flick(Engine& engine, SplatGame& game, ecs::Entity& p)
{
    if (engine.time() - lastShootTime < flickCooldown)
        return;
    lastShootTime = engine.time();
    emit_shot(engine, game, p, splashSpeed, splashDeg, splashCount, lifetime);
}

void Weapon::roller_roll(Engine& engine, SplatGame& game, ecs::Entity& p)
{
    if (engine.time() - lastRollTime < 1.0f / std::max(gWeaponScale.rollerRate, 1.0f))
        return;
    lastRollTime = engine.time();

    var& w = engine.world();
    const var& t = w.get<scene::Transform>(p);
    const var fwd = t.forward();
    const math::vec3 right = math::normalize(math::cross(fwd, math::vec3{0, 1, 0}));
    const math::vec3 center =
        t.position + fwd * gWeaponScale.rollerForward + math::vec3{0, gWeaponScale.rollerHeight, 0};

    const int lanes = std::max(1, rollerLanes);
    for (int i = 0; i < lanes; ++i)
    {
        const float s = lanes == 1 ? 0.0f : (float(i) / float(lanes - 1)) * 2.0f - 1.0f;
        paint_ray(engine, game, center + right * (s * rollerHalfWidth), math::vec3{0, -1, 0}, paintRayDepth,
                  rollerStampSize, fwd);
    }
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
