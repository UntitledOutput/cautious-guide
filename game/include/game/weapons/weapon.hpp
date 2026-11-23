#pragma once

#include "core/engine.hpp"
#include "ecs/entity.hpp"
#include "formats/text_params.hpp"
#include "math/vector.hpp"

#include <string>

struct SplatGame;

struct Weapon
{
    float particleSpeed = 600.0f;
    float particleDrag = 0.0f;
    float particleGravity = -3600.0f;
    float particleSize = 1.0f;
    float inkPaintSize = 2.0f;
    float shootCooldown = 0.1f;
    int shootCount = 3;

    std::string infoName = "Shot_First_00";
    std::string type = "Shot";
    TextParams params;
    float spreadDeg = 12.0f;
    float spreadJumpDeg = 18.0f;
    float straightTime = 0.05f;

    ecs::Entity model = ecs::null_entity;
    float lifetime = 1.0f;
    float fireMoveSpeed = 57.6f;
    float chargeRangeMin = 120.0f;
    float chargeRangeMax = 266.0f;
    float chargeRangeFull = 346.0f;
    float chargeMoveScale = 0.2f;
    float chargeTrailSize = 0.7f;
    float chargeTrailSpacing = 16.0f;
    float rollerStampSize = 1.2f;
    float paintRayDepth = 40.0f;
    int rollerLanes = 5;
    bool wasHeld = false;
    float chargeTime = 0.0f;
    float chargeMinTime = 0.13f;
    float chargeMaxTime = 1.0f;
    float chargeSpeedLow = 800.0f;
    float chargeSpeedHigh = 1600.0f;
    float chargeSpeedFull = 2400.0f;
    float rollerHalfWidth = 13.0f;
    int splashCount = 10;
    float splashSpeed = 800.0f;
    float splashDeg = 30.0f;
    float flickCooldown = 0.33f;

    void emit_shot(Engine& engine, SplatGame& game, ecs::Entity& p, float speed, float spreadDeg, int count,
                   float life);
    bool muzzle(Engine& engine, ecs::Entity& p, math::vec3& pos, math::vec3& dir) const;
    bool paint_ray(Engine& engine, SplatGame& game, math::vec3 from, math::vec3 dir, float dist, float size,
                   math::vec3 stampDir, float* hitDistance = nullptr) const;
    void fire_charge(Engine& engine, SplatGame& game, ecs::Entity& p);
    void roller_flick(Engine& engine, SplatGame& game, ecs::Entity& p);
    void roller_roll(Engine& engine, SplatGame& game, ecs::Entity& p);

    float aimRange = 200.f;

    ecs::Entity paintEmitter;

    void shoot(Engine& engine, SplatGame& game, ecs::Entity& p);

private:
    float lastShootTime = 0.0f;
    float lastRollTime = 0.0f;
};

void update_player_weapons(Engine& engine, SplatGame& game, float dt);
