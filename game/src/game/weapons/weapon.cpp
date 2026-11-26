#include "game/weapons/weapon.hpp"

#include "../player/player_internal.hpp"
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
#include <cstdlib>

void update_player_weapons(Engine& engine, SplatGame& game, float dt)
{
    engine.world().view<Player>().each(
        [&](ecs::Entity e, Player& p)
        {
            auto* weapon = engine.world().try_get<Weapon>(p.weapon);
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

bool Weapon::muzzle(Engine& engine, ecs::Entity& p, math::vec3& pos, math::vec3& dir) const
{
    auto& w = engine.world();
    const auto& player = w.get<Player>(p);
    const auto& model = w.get<ModelRenderer>(player.model);

    const u32 shootBone = scene::find_node(engine.models(), model.model, "weapon");
    const auto* pose = w.try_get<Pose>(player.model);
    const math::mat4 modelWorld = w.get<scene::Transform>(p).matrix() * w.get<scene::Transform>(player.model).matrix();
    const math::mat4 bone =
        pose && shootBone < pose->nodeWorld.size() ? pose->nodeWorld[shootBone] : math::mat4::identity();
    pos = math::position(modelWorld * bone);

    const auto aim = camera_aim(engine, p, aimRange);
    dir = aim.target - pos;
    dir = math::length(dir) > 2.f ? math::normalize(dir) : aim.dir;
    return true;
}

bool Weapon::paint_ray(Engine& engine, SplatGame& game, math::vec3 from, math::vec3 dir, float dist, float size,
                       math::vec3 stampDir, float* hitDistance) const
{
    auto& w = engine.world();
    physics::CastFilter filter;
    filter.mask = L_Ground;
    const auto hit = engine.physics().raycast(w, from, dir, dist, filter);
    if (!hit)
        return false;
    if (hitDistance)
        *hitDistance = hit->distance;

    const InkEmitter* ink = w.try_get<InkEmitter>(paintEmitter);
    if (!ink)
        return true;
    if (fx::PaintableObject* target = game.paint->resolvePaintable(hit->entity))
    {
        const int stamp = ink->stamps.empty() ? -1 : ink->stamps[game.next_stamp(ink->stamps.size())];
        game.paint->apply_paint(*target, hit->point, hit->normal, ink->color, size, stamp, stampDir, ink->heightRange);
        const float radius = stamp >= 0 ? size * game.paint->stampScale : size;
        game.splatPoints.paint(ink->owner, ink->color, hit->point, hit->normal, radius * 0.6f);
    }
    return true;
}

void Weapon::emit_shot(Engine& engine, SplatGame& game, ecs::Entity& p, float speed, float spreadDeg, int count,
                       float life)
{
    math::vec3 pos, dir;
    muzzle(engine, p, pos, dir);

    auto& particleSys = engine.world().get<fx::ParticleEmitter>(paintEmitter);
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
    const auto& player = engine.world().get<Player>(p);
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

    auto& w = engine.world();
    const auto& t = w.get<scene::Transform>(p);
    const auto fwd = t.forward();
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
