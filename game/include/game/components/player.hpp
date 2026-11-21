#pragma once
#include "engine.hpp"
#include "core/ecs.hpp"

struct SplatGame;

struct Player
{
    float moveSpeed = 3.0f;
    float jumpSpeed = 30.0f;
    float gravity = 80.0f;
    float verticalVelocity = 0.0f;

    bool swimming = false;

    math::vec2 moveInput{}; // stick, x = right, y = forward
    bool shooting = false;
    bool wasGrounded = true;
    std::string weaponClass = "Nrml"; // clip suffix: Nrml, Chrg, Rllr, Glng, BBll

    ecs::Entity weapon;
    ecs::Entity model;
};

namespace PlayerAnim
{
    constexpr u32 Body = 0;
    constexpr u32 Throw = 1;
} // namespace PlayerAnim

void setup_player_animator(Engine& engine, ecs::Entity model, const std::string& weaponClass = "Nrml");
void trigger_animation(ecs::World& w, ecs::Entity model, u32 layer, std::string trigger);

struct Weapon 
{
    float particleSpeed = 10.0f;
    float particleSize = 1.0f;
    float inkPaintSize = 2.0f;
    float shootCooldown = 0.1f;
    int shootCount = 3;

    ecs::Entity paintEmitter;

    void shoot(Engine& engine, SplatGame& game, ecs::Entity& p);

private:
    float lastShootTime = 0.0f;
};

void update_player(Engine& engine, SplatGame& game, float delta); // camera, per frame
void update_player_movement(Engine& engine, float dt); // fixed tick


struct PlayerCamera
{
    float angle;
    float yValue = 0.75f;

    float centerRadius = 5.f;
    float edgeRadius = 4.f;

    float yLookOffset = 1.f;
    float yScale = 1.f;

    float angleSensitivity = 0.05f;
    float ySensitivity = 0.2f;

    ecs::Entity player = ecs::null_entity;
};