#include "game/player/player.hpp"

#include "animation/animator.hpp"
#include "animation/pose.hpp"
#include "game/free_cam.hpp"
#include "game/game.hpp"
#include "game/map/map.hpp"
#include "game/paint.hpp"
#include "game/weapons/weapon_params.hpp"
#include "graphics/model_renderer.hpp"
#include "math/math.hpp"
#include "player_internal.hpp"
#include "scene/transform.hpp"
#include "scene/transform_system.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

namespace
{
    std::string pick_body_clip(const graphics::ModelCache& models, graphics::ModelHandle model, const Player& p)
    {
        auto _has = [&](const std::string& n) { return AnimationRef::from_name(model, n, models).valid(); };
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
            gait + dir + action + "_" + w,   gait + dir + "Hold_" + w,
            gait + action + "_" + w,         gait + "Hold_" + w,
            "Walk" + dir + action + "_" + w, gait,
        };
        for (const auto& t : tries)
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
}

void update_player_visibility(ecs::World& w, const Player& p, bool submerged)
{
    const bool body = !p.squidShown;
    const bool useHlf = body && p.transforming && p.useHlfForTransitions && p.hlf != ecs::null_entity;

    w.get<ModelRenderer>(p.model).visible = body && !useHlf;
    for (ecs::Entity part : p.outfit)
        if (auto* mr = w.try_get<ModelRenderer>(part))
            mr->visible = body;
    if (auto* hm = w.try_get<ModelRenderer>(p.hlf))
        hm->visible = useHlf;

    if (auto* sq = w.try_get<ModelRenderer>(p.squid))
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
    engine.world().view<scene::Transform, PlayerCamera>().each(
        [&](ecs::Entity e, scene::Transform& wt, PlayerCamera& _cam)
        {
            if (engine.world().contains<FreeCam>(e))
                return;

            if (engine.input().is_mouse_captured())
            {
                const auto stick = engine.actions().axis2(engine.actions().find("look"));
                const auto mouse = engine.input().mouse_delta();
                const float pitchRange = math::radians(_cam.pitchDown - _cam.pitchUp);

                const float yaw = stick.x * _cam.sensitivity * deltaTime + mouse.x * _cam.sensitivity * _cam.mouseScale;
                const float pitch =
                    stick.y * _cam.sensitivity * deltaTime + mouse.y * _cam.sensitivity * _cam.mouseScale;

                _cam.angle -= yaw;
                _cam.yValue = std::clamp(_cam.yValue + pitch / pitchRange, 0.f, 1.f);
            }

            const auto* target = engine.world().try_get<scene::Transform>(_cam.player);
            if (!target)
                return;
            const auto playerEntity = _cam.player;
            const math::vec3 targetPosition =
                scene::interpolated_position(engine.world(), playerEntity, engine.tick_alpha());
            if (!_cam.followInit)
            {
                _cam.followTarget = targetPosition;
                _cam.followInit = true;
            }
            const float kh = 1.f - std::exp(-_cam.followSharpnessH * deltaTime);
            const float kv = 1.f - std::exp(-_cam.followSharpnessV * deltaTime);
            _cam.followTarget.x = math::lerp(_cam.followTarget.x, targetPosition.x, kh);
            _cam.followTarget.z = math::lerp(_cam.followTarget.z, targetPosition.z, kh);
            _cam.followTarget.y = math::lerp(_cam.followTarget.y, targetPosition.y, kv);
            const auto playerPosition = targetPosition;
            const float frames = deltaTime * 60.f;
            const auto* controller = engine.world().try_get<physics::CharacterController>(playerEntity);
            const bool airborne = controller && !controller->grounded;

            if (!_cam.followInit)
            {
                _cam.smoothY = playerPosition.y;
                _cam.followInit = true;
            }
            if (airborne && !_cam.wasAirborne)
            {
                _cam.followRate = 0.03f;
                _cam.airFrames = 0.f;
            }
            if (airborne)
            {
                _cam.airFrames += frames;
                _cam.followRate = 0.03f + 3.08e-5f * std::pow(std::max(_cam.airFrames - 3.f, 0.f), 2.3f);
            }
            else
                _cam.followRate = 0.25f - (0.25f - _cam.followRate) * std::pow(1.f - 0.0099f, frames);
            _cam.followRate = std::min(_cam.followRate, 1.f);
            _cam.wasAirborne = airborne;
            _cam.smoothY += (playerPosition.y - _cam.smoothY) * (1.f - std::pow(1.f - _cam.followRate, frames));

            if (const auto* pl = engine.world().try_get<Player>(playerEntity); pl && math::length(pl->moveInput) > 0.1f)
            {
                const auto facing = math::rotate(target->rotation, math::vec3{0, 0, 1});
                const float behind = std::atan2(-facing.x, -facing.z);
                const float gap = std::remainder(behind - _cam.angle, 6.28318531f);
                _cam.angle += gap * (1.f - std::pow(1.f - _cam.swingRate, frames));
            }

            const float pitchDeg = math::lerp(_cam.pitchUp, _cam.pitchDown, _cam.yValue);
            const float aim = std::clamp((-pitchDeg + 7.5f) / 67.5f, -1.f, 1.f);
            float lookHeight = _cam.pivotHeight;
            if (aim > 0.f)
            {
                const float a = _cam.pivotHeight, b = _cam.pivotHeight + 1.f, c = _cam.pivotHeight + 5.f;
                const float u = 1.f - aim;
                lookHeight = u * u * u * a + 3.f * u * u * aim * b + 3.f * u * aim * aim * c + aim * aim * aim * c;
            }
            const float pitch = math::radians(pitchDeg);
            const float dist = sample_curve(_cam.distanceCurve, pitchDeg) * _cam.distanceScale;

            const math::vec3 up{0, 1, 0};
            const math::vec3 flatForward{-std::sin(_cam.angle), 0.f, -std::cos(_cam.angle)};
            const auto lookAt = playerPosition + up *lookHeight + flatForward * _cam.lookAhead;
            const math::vec3 cameraBase{playerPosition.x, _cam.smoothY, playerPosition.z};

            const auto dir = math::vec3{-std::sin(_cam.angle) * std::cos(pitch), -std::sin(pitch),
                                        -std::cos(_cam.angle) * std::cos(pitch)};

            const auto head = cameraBase + up * lookHeight;
            const auto desired = head + flatForward * _cam.lookAhead - dir * dist;
            const auto toCam = desired - head;
            const float fullLen = math::length(toCam);

            physics::CastFilter filter;
            filter.ignore = playerEntity;
            filter.mask = _cam.collisionMask;
            float wanted = 1.f;
            if (fullLen > 1e-4f)
                if (auto hit = engine.physics().sphere_cast(engine.world(), head, _cam.collisionRadius, toCam / fullLen,
                                                            fullLen, filter))
                    wanted = std::max(0.f, hit->distance / fullLen);

            if (_cam.currentDist < 0.f || wanted < _cam.currentDist)
                _cam.currentDist = wanted;
            else
                _cam.currentDist =
                    math::lerp(_cam.currentDist, wanted, 1.f - std::exp(-_cam.returnSharpness * deltaTime));

            wt.position = head + toCam * _cam.currentDist;
            const auto view = lookAt - wt.position;
            wt.rotation = math::look_rotation(math::length(view) > 1e-3f ? math::normalize(view) : dir, up);
        });

    engine.world().view<Weapon>().each(
        [&](ecs::Entity e, Weapon& w)
        {
            auto& particleSys = engine.world().get<fx::ParticleEmitter>(w.paintEmitter);
            particleSys.size = w.particleSize;
            particleSys.collisionRadius = w.particleSize * 0.5f;
            particleSys.drag = w.particleDrag;
            particleSys.gravity = {0.0f, w.particleGravity, 0.0f, 0.0f};
            particleSys.gravityDelay = w.straightTime;

            auto& inkEmitter = engine.world().get<InkEmitter>(w.paintEmitter);
            inkEmitter.splatSize = w.inkPaintSize;
        });

    engine.world().view<scene::Transform, Player, physics::CharacterController>().each(
        [&](ecs::Entity e, scene::Transform& wt, Player& p, physics::CharacterController& cc)
        {
            auto& weapon = engine.world().get<Weapon>(p.weapon);
            const auto& models = engine.models();
            const auto modelHandle = engine.world().get<ModelRenderer>(p.model).model;

            const bool controlled = p.local && !p.inputLocked;
            const bool swimHeld = controlled && engine.actions().down(engine.actions().find("swim"));
            const bool shootHeld = controlled && engine.actions().down(engine.actions().find("shoot"));
            p.shooting = shootHeld && !swimHeld;

            auto request = [&](const std::string& clip)
            { trigger_animation(engine.world(), p.model, PlayerAnim::Body, clip); };
            auto* animator = engine.world().try_get<Animator>(p.model);
            auto* ma = engine.world().try_get<MaterialAnimator>(p.model);
            auto* sma = engine.world().try_get<MaterialAnimator>(p.model);

            p.blinkTimer -= deltaTime;
            if (p.blinkTimer <= 0.0f)
            {
                ma->play("Blink");
                sma->play("Sqd_Blink");
                p.blinkTimer = 2.0f + float(std::rand() % 300) / 100.0f;
            }


            ma->hold_frame("Color_Skin", float(p.skinIndex));
            ma->hold_frame("Color_Eye", float(p.eyeIndex));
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


            if (auto* sa = engine.world().try_get<Animator>(p.squid); sa && p.squidShown)
            {
                const auto& layer = sa->layers[0];
                std::string want;
                if (cc.grounded != p.wasGrounded)
                    want = cc.grounded ? "Sqd_Jump_Ed" : "Sqd_Jump_St";
                else if (!layer.busy(engine.models()))
                    want = !cc.grounded ? "Sqd_Jump" : (math::length(p.moveInput) > 0.1f ? "Sqd_Walk" : "Sqd_Wait");
                if (!want.empty() && layer.target_clip(engine.models()) != want)
                    trigger_animation(engine.world(), p.squid, 0, want);
            }

            if (auto* st = engine.world().try_get<scene::Transform>(p.squid))
            {
                math::quat target = math::quat::identity();
                if (p.climbing && p.squidShown)
                {
                    const auto n = math::normalize(math::rotate(math::conjugate(wt.rotation), p.wallNormal));
                    target = math::from_to(math::vec3{0, 1, 0}, n);
                }
                st->rotation = math::nlerp(st->rotation, target, 1.f - std::exp(-p.squidTiltSharpness * deltaTime));
            }

            const auto& probe = engine.world().get<fx::PaintProbe>(e);
            const int team = engine.world().get<InkEmitter>(weapon.paintEmitter).color;
            const bool submerged = p.swimming && (p.climbing || (cc.grounded && probe.result.team == team));
            update_player_visibility(engine.world(), p, submerged);

            p.wasGrounded = cc.grounded;
        });
}
