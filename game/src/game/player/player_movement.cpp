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

#include <algorithm>
#include <cmath>

void update_player_movement(Engine& engine, float dt)
{
    auto& w = engine.world();
    auto cameraEntity = w.view<PlayerCamera>().first();
    const bool hasControl = cameraEntity != ecs::null_entity && !w.contains<FreeCam>(cameraEntity);
    const auto* freeCam = cameraEntity != ecs::null_entity ? w.try_get<FreeCam>(cameraEntity) : nullptr;
    const bool mirroring = freeCam && freeCam->followCemu && freeCam->mirrorPlayer && freeCam->cemuConnected;

    w.view<scene::Transform, Player, physics::CharacterController>().each(
        [&](ecs::Entity e, scene::Transform& wt, Player& p, physics::CharacterController& cc)
        {
            if (mirroring)
                return;

            if (wt.position.y < -100)
            {
                wt.position.y = 100;
            }

            const bool controlled = hasControl && p.local && !p.inputLocked;

            const auto& probe = w.get<fx::PaintProbe>(e);
            const int team = w.get<InkEmitter>(w.get<Weapon>(p.weapon).paintEmitter).color;
            const bool inOwnInk = probe.result.team == team;
            const bool inEnemyInk = probe.result.team >= 0 && !inOwnInk;

            auto move = math::vec3{};
            auto camForward = -wt.forward();
            math::vec2 moveAxis{};
            if (controlled)
            {
                camForward = -w.get<scene::Transform>(cameraEntity).forward();
                camForward.y = 0;
                camForward = math::normalize(camForward);
                const auto camRight =
                    math::rotate(math::look_rotation(camForward, math::vec3{0, 1, 0}), math::vec3{1, 0, 0});

                moveAxis = engine.actions().axis2(engine.actions().find("move"));
                move = camForward * moveAxis.y + camRight * moveAxis.x;
                if (math::dot(move, move) > 1.0f)
                    move = math::normalize(move);
            }
            const float moveAmount = math::length(move);

            p.strafeTimer = p.shooting ? p.strafeLinger : std::max(0.f, p.strafeTimer - dt);
            p.strafing = controlled && (p.shooting || p.strafeTimer > 0.f);

            p.sinceGrounded = cc.grounded ? 0.f : p.sinceGrounded + dt;
            p.sinceJumpPressed = controlled && engine.actions().pressed(engine.actions().find("jump"))
                                     ? 0.f
                                     : p.sinceJumpPressed + dt;
            p.climbCooldown = std::max(0.f, p.climbCooldown - dt);
            const bool jumpQueued = p.sinceJumpPressed <= p.jumpBuffer;

            auto turn_to = [&](math::vec3 dir, float sharpness)
            {
                const auto target = math::look_rotation(-dir, math::vec3{0, 1, 0});
                wt.rotation = math::slerp(wt.rotation, target, 1.f - std::exp(-sharpness * dt));
            };

            const auto wallDir = p.climbing ? -p.wallNormal : moveAmount > 0.05f ? move / moveAmount : wt.forward();
            const auto chest = wt.position + math::vec3{0, p.wallProbeHeight, 0};
            const auto wallHit =
                engine.physics().raycast(w, chest, wallDir, p.wallProbeDistance, {.mask = cc.mask, .ignore = e});

            bool wallInk = false;
            if (auto* wp = w.try_get<fx::PaintProbe>(p.wallProbe))
            {
                w.get<scene::Transform>(p.wallProbe).position = chest;
                wp->direction = wallDir;
                wp->distance = p.wallProbeDistance;
                wallInk = wp->result.team == team;
            }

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
                        p.climbing = false;
                    else if (cc.grounded && math::dot(move, -p.wallNormal) < 0.f)
                        p.climbing = false;
                }
            }
            else if (onInkedWall && p.climbCooldown <= 0.f && wallHit->normal.y < walkableY - 0.05f &&
                     wallHit->normal.y > -0.7f && math::dot(move, -wallHit->normal) > 0.3f)
            {
                p.climbing = true;
                p.wallNormal = wallHit->normal;
            }

            float targetSpeed = p.moveSpeed;
            if (p.climbing)
                targetSpeed *= p.climbSpeedScale;
            else if (p.swimming)
                targetSpeed *= inOwnInk ? 2.0f : 0.4f;
            else if (inEnemyInk)
                targetSpeed *= 0.5f;

            if (cc.grounded || p.climbing)
                p.takeoffSpeed = targetSpeed;
            else
                targetSpeed = p.takeoffSpeed;
            const float desiredSpeed = targetSpeed * std::pow(std::min(moveAmount, 1.f), p.stickCurve);
            if (moveAmount > 0.05f)
                p.moveDir = move / moveAmount;
            if (desiredSpeed >= p.currentSpeed)
                p.currentSpeed = std::min(desiredSpeed, p.currentSpeed + p.accel * dt);
            else if (p.swimming && !p.climbing)
                p.currentSpeed =
                    std::max(desiredSpeed, p.currentSpeed - (p.glideDecel + p.glideDrag * p.currentSpeed) * dt);
            else
                p.currentSpeed = std::max(desiredSpeed, p.currentSpeed - p.stopDecel * dt);

            if (!cc.grounded && !p.climbing)
            {
                if (moveAmount > 0.05f)
                {
                    const auto target =
                        (move / moveAmount) * (p.airSpeed * std::pow(std::min(moveAmount, 1.f), p.stickCurve));
                    const auto diff = target - p.horizontalVelocity;
                    const float len = math::length(diff);
                    const float step = p.airAccel * dt;
                    p.horizontalVelocity = len <= step ? target : p.horizontalVelocity + diff * (step / len);
                }
                p.horizontalVelocity = p.horizontalVelocity * std::pow(p.airDragH, dt * 60.f);
                p.currentSpeed = math::length(p.horizontalVelocity);
                if (p.currentSpeed > 1e-3f)
                    p.moveDir = p.horizontalVelocity / p.currentSpeed;
            }
            else
                p.horizontalVelocity = p.moveDir * p.currentSpeed;

            bool wallJump = false;
            if (p.climbing)
            {
                const auto n = p.wallNormal;
                const auto wallUp = math::normalize(math::vec3{0, 1, 0} - n * n.y);
                const float intoWall = math::dot(move, -n);
                const auto along = move + n * intoWall;

                auto vel = wallUp * (intoWall * p.currentSpeed) + along * p.currentSpeed - n * p.wallStick;
                if (moveAmount < 0.05f)
                    vel -= wallUp * p.wallSlideSpeed;

                const auto face = math::vec3{-n.x, 0, -n.z};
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
                const auto flat = math::vec3{-p.wallNormal.x, 0, -p.wallNormal.z};
                if (math::length(flat) > 0.3f)
                {
                    const float radius = w.get<physics::Collider>(e).capsule.radius;
                    const auto from =
                        chest + math::normalize(flat) * (radius + 1.f) + math::vec3{0, p.ledgeSearchHeight, 0};
                    const auto top = engine.physics().raycast(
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

            const bool jumpHeld = controlled && engine.actions().down(engine.actions().find("jump"));
            if (cc.grounded && p.verticalVelocity <= 0.f)
            {
                p.verticalVelocity = -1.0f;
                p.airTime = 0.f;
                p.jumping = false;
            }
            else if (!cc.grounded)
            {
                if (cc.hitCeiling && p.verticalVelocity > 0.0f)
                    p.verticalVelocity = 0.0f;
                p.airTime += dt;
                const bool light =
                    p.jumping && (p.airTime < p.lightMinTime || (jumpHeld && p.airTime < p.lightMaxTime));
                if (!light)
                    p.jumping = false;
                const float g = light ? p.lightGravity : p.gravity;
                p.verticalVelocity = p.verticalVelocity * std::pow(p.airDrag, dt * 60.f) - g * dt;
            }

            const bool canJump = p.sinceGrounded <= p.coyoteTime && p.verticalVelocity <= 0.f;
            if (wallJump || (jumpQueued && canJump))
            {
                p.verticalVelocity = p.jumpSpeed;
                p.sinceJumpPressed = p.sinceGrounded = 1e3f;
                p.jumping = true;
                p.airTime = 0.f;
            }

            const math::vec3 vel = p.horizontalVelocity + math::vec3{0, p.verticalVelocity, 0};
            engine.physics().move_character(w, e, vel * dt);
        });
}
