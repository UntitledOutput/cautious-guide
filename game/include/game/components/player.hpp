#pragma once
#include "core/ecs.hpp"
#include "engine.hpp"
#include "loaders/text_params.hpp"

struct SplatGame;

struct HairChain
{
    std::array<int, 4> nodes{-1, -1, -1, -1};
    std::array<math::vec3, 4> pos{};
    std::array<math::vec3, 4> prev{};
    bool initialized = false;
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

    math::vec2 moveInput{}; // stick, x = right, y = forward
    bool shooting = false;
    bool wasGrounded = true;
    std::string weaponClass = "Nrml"; // clip suffix: Nrml, Chrg, Rllr, Glng, BBll

    bool strafing = false;
    float strafeTimer = 0.f;
    float strafeLinger = 0.3f; // keep facing the reticle briefly after letting go of shoot
    float turnSharpness = 10.f;
    float strafeTurnSharpness = 30.f;

    float aimWeight = 0.f;
    float aimBlendSpeed = 10.f;
    float aimShoulderHeight = 9.f; // where aim pitch is measured from
    float aimPitchBias = 0.f; // degrees, cancels pitch already baked into the clips
    std::vector<std::pair<std::string, float>> aimBones = {{"spine1", 0.5f}, {"spine2", 0.3f}, {"neck", 0.2f}};

    math::vec4 eyeColor{1.0f, 0.2f, 0.0f, 1.0f};

    ecs::Entity wallProbe = ecs::null_entity;
    bool climbing = false;
    math::vec3 wallNormal{};
    float wallProbeHeight = 4.f;
    float wallProbeDistance = 5.f; // capsule radius is 3
    float climbSpeedScale = 1.6f; // same as swimming in own ink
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
    float ledgeSearchHeight = 6.f; // how far above the chest to look for the top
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


    ecs::Entity weapon;
    ecs::Entity model;
    std::vector<ecs::Entity> outfit; // gear following the body, hidden with it
    ecs::Entity squid = ecs::null_entity;
    HairPhysics hair;
};


void apply_player_hair(Engine& engine, float dt);


namespace PlayerAnim
{
    constexpr u32 Body = 0;
    constexpr u32 Throw = 1;
} // namespace PlayerAnim

void setup_squid_animator(Engine& engine, ecs::Entity model);
void setup_player_animator(Engine& engine, ecs::Entity model, const std::string& weaponClass = "Nrml");
void trigger_animation(ecs::World& w, ecs::Entity model, u32 layer, std::string trigger);
void apply_player_aim(Engine& engine, float dt);
void update_player_weapons(Engine& engine, SplatGame& game, float dt);
void update_player_stain(Engine& engine, float dt);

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

void update_player(Engine& engine, SplatGame& game, float delta); // camera, per frame
void update_player_movement(Engine& engine, float dt); // fixed tick
void update_player_materials(Engine& engine, SplatGame& game);

struct CameraCurvePoint
{
    float pitch;
    float distance;
};

struct PlayerCamera
{
    float angle = 0.f;
    float yValue = 0.4457f;

    float pitchUp = -50.f;
    float pitchDown = 79.f;

    float pivotHeight = 22.f;
    float lookAhead = 5.f;
    float distanceScale = 1.f;

    std::vector<CameraCurvePoint> distanceCurve = {
        {-50.0f, 38.8f}, {-42.1f, 40.7f}, {-33.6f, 46.1f}, {-27.6f, 48.6f}, {-15.0f, 57.5f},
        {-9.1f, 61.2f},  {-2.5f, 65.1f},  {3.4f, 66.8f},   {10.0f, 68.4f},  {22.5f, 69.6f},
        {42.9f, 69.8f},  {62.4f, 70.0f},  {72.3f, 70.3f},  {78.9f, 70.9f},
    };

    float sensitivity = 3.7f; // rad/s at full stick, mouse scales off it too
    float mouseScale = 0.002f; // fixed, tuned once so mouse and stick feel matched

    float collisionRadius = 1.f;
    float returnSharpness = 6.f; // easing back out after a wall clears
    float currentDist = -1.f;
    u32 collisionMask = 1 << 0; // ground only

    ecs::Entity player = ecs::null_entity;
};
