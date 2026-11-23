#pragma once

#include "core/engine.hpp"
#include "formats/text_params.hpp"

#include <string>
#include <string_view>
#include <vector>

struct Weapon;
struct Player;

struct WeaponInfo
{
    std::string name;
    std::string type;
    std::string modelName;
    std::string paramFile;
    std::string arcName;
    int id = 0;
};

constexpr float kGameFps = 60.0f;

struct WeaponUnitScale
{
    float speed = 15.0f;
    float particleSize = 1.0f;
    float paintSize = 2.0f;
    float gravity = -500.0f;

    float distance = 1.0f;
    float fireRate = 1.0f;
    float spread = 1.0f;
    float straightTime = 1.0f;
    float lifetime = 1.0f;
    float fireMoveSpeed = 4.0f;
    float muzzleOffset = 2.0f;

    float chargeTime = 1.0f;
    float chargeRange = 6.0f;
    float chargeMoveScale = 1.0f;
    float chargeTrailSize = 0.35f;
    float chargeTrailSpacing = 3.0f;

    float rollerWidth = 1.0f;
    float rollerStampSize = 1.0f;
    int rollerLanes = 5;
    float rollerRate = 30.0f;
    float rollerForward = 6.0f;
    float rollerHeight = 6.0f;
    float splashCount = 1.0f;
    float splashSpeed = 1.0f;
    float splashSpread = 1.0f;
    float flickCooldown = 1.0f;

    float paintRayDepth = 40.0f;
};

inline WeaponUnitScale gWeaponScale;

const std::vector<WeaponInfo>& weapon_list(Engine& engine);
const WeaponInfo* find_weapon(Engine& engine, std::string_view name);
TextParams load_weapon_params(Engine& engine, const WeaponInfo& info);
void apply_weapon_params(Engine& engine, Weapon& weapon, Player& player, std::string_view name);
std::string weapon_anim_class(std::string_view type);
