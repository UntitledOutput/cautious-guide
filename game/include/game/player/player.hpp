#pragma once
#include "core/engine.hpp"
#include "ecs/world.hpp"
#include "formats/text_params.hpp"
#include "game/weapons/weapon.hpp"

#include <array>
#include <string>
#include <utility>
#include <vector>

struct SplatGame;

struct HairChain
{
    std::array<int, 4> nodes{-1, -1, -1, -1};
    std::array<math::vec3, 4> pos{};
    std::array<math::vec3, 4> prev{};
    bool initialized = false;
    bool searched = false;
    std::vector<int> subtree;
};

struct HairPhysics
{
    std::array<HairChain, 2> chains;
    bool enabled = true;
    float stiffness = 6.0f;
    float damping = 0.85f;
    float gravity = 100.0f;
    float maxStep = 1.0f / 60.0f;
    float teleportDistance = 50.0f;
};

struct Player
{
    float moveSpeed = 3.0f;
    float jumpSpeed = 30.0f;
    float gravity = 80.0f;
    float verticalVelocity = 0.0f;

    bool swimming = false;

    math::vec2 moveInput{};
    bool shooting = false;
    bool wasGrounded = true;
    std::string weaponClass = "Nrml";

    bool strafing = false;
    float strafeTimer = 0.f;
    float strafeLinger = 0.3f;
    float turnSharpness = 10.f;
    float strafeTurnSharpness = 30.f;

    float aimWeight = 0.f;
    float aimBlendSpeed = 10.f;
    float aimShoulderHeight = 9.f;
    float aimPitchBias = 0.f;
    std::vector<std::pair<std::string, float>> aimBones = {{"spine1", 0.5f}, {"spine2", 0.3f}, {"neck", 0.2f}};

    ecs::Entity wallProbe = ecs::null_entity;
    bool climbing = false;
    math::vec3 wallNormal{};
    float wallProbeHeight = 4.f;
    float wallProbeDistance = 5.f;
    float climbSpeedScale = 1.6f;
    float wallStick = 5.f;
    float wallSlideSpeed = 0.f;
    float currentSpeed = 0.f;
    float takeoffSpeed = 0.f;
    float speedSharpness = 12.f;

    float coyoteTime = 0.1f;
    float jumpBuffer = 0.12f;
    float sinceGrounded = 0.f;
    float sinceJumpPressed = 1.f;

    float climbCooldown = 0.f;
    float wallJumpCooldown = 0.25f;
    float wallNormalSharpness = 20.f;
    float ledgeSearchHeight = 6.f;
    float ledgeClearance = 1.f;

    math::vec4 stainColor{0.0f, 0.0f, 0.0f, 1.0f};
    float stainAmount = 0.0f;
    float stainFadeTime = 3.0f;

    float runSpeed = 57.6f;

    bool squidShown = false;
    float toSquidTimer = 0.0f;
    float toSquidMaxTime = 0.6f;

    ecs::Entity hlf = ecs::null_entity;
    bool useHlfForTransitions = true;
    bool transforming = false;
    float toHumanMaxTime = 0.5f;

    float squidTiltSharpness = 15.f;
    float accel = 360.f;
    float stopDecel = 288.f;
    float glideDecel = 118.8f;
    float glideDrag = 1.62f;
    float stickCurve = 4.f;
    float airDrag = 0.98f;
    float airTime = 0.f;
    bool jumping = false;
    float lightGravity = 103.f;
    float lightMinTime = 0.13f;
    float lightMaxTime = 0.5f;
    float airSpeed = 52.5f;
    float airAccel = 240.f;
    float airDragH = 0.998f;
    math::vec3 horizontalVelocity{};
    math::vec3 moveDir{};

    ecs::Entity weapon;
    ecs::Entity model;
    std::vector<ecs::Entity> outfit;
    ecs::Entity squid = ecs::null_entity;
    HairPhysics hair;

    float blinkTimer = 3.0f;
    bool local = true;
    bool inputLocked = false;
    int team = 0;
    std::string name;
    int skinIndex;
    int eyeIndex;
};

void apply_player_hair(Engine& engine, float dt);

namespace PlayerAnim
{
    constexpr u32 Body = 0;
    constexpr u32 Throw = 1;
}

void setup_squid_animator(Engine& engine, ecs::Entity model);
void setup_player_animator(Engine& engine, ecs::Entity model, const std::string& weaponClass = "Nrml");
void trigger_animation(ecs::World& w, ecs::Entity model, u32 layer, std::string trigger);
void apply_player_aim(Engine& engine, float dt);
void update_player_stain(Engine& engine, float dt);

void update_player(Engine& engine, SplatGame& game, float delta);
void update_player_movement(Engine& engine, float dt);
void update_player_materials(Engine& engine, SplatGame& game);

struct CameraCurvePoint
{
    float pitch;
    float distance;
};

struct PlayerCamera
{
    float pivotHeight = 16.5f;
    float sensitivity = 3.854f;
    float swingRate = 0.03f;
    float smoothY = 0.f;
    float followRate = 0.03f;
    float airFrames = 0.f;
    bool followInit = false;
    bool wasAirborne = false;

    float angle = 0.f;
    float yValue = 0.4457f;

    float pitchUp = -50.f;
    float pitchDown = 79.f;

    float lookAhead = 5.f;
    float distanceScale = 1.f;

    std::vector<CameraCurvePoint> distanceCurve = {
        {-50.0f, 38.8f}, {-42.1f, 40.7f}, {-33.6f, 46.1f}, {-27.6f, 48.6f}, {-15.0f, 57.5f},
        {-9.1f, 61.2f},  {-2.5f, 65.1f},  {3.4f, 66.8f},   {10.0f, 68.4f},  {22.5f, 69.6f},
        {42.9f, 69.8f},  {62.4f, 70.0f},  {72.3f, 70.3f},  {78.9f, 70.9f},
    };

    float mouseScale = 0.002f;

    float collisionRadius = 1.f;
    float returnSharpness = 6.f;
    float currentDist = -1.f;
    u32 collisionMask = 1 << 0;

        math::vec3 followTarget{};
    float followSharpnessH = 8.f;
    float followSharpnessV = 4.f;

    ecs::Entity player = ecs::null_entity;
};
