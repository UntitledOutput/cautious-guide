#pragma once

#include "engine.hpp"
#include "loaders/text_params.hpp"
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
    int id = 0;
};

constexpr float kGameFps = 60.0f;
struct WeaponUnitScale
{
    float speed = 80.0f;
    float particleSize = 1.0f;
    float paintSize = 2.0f;
};

inline WeaponUnitScale gWeaponScale;

const std::vector<WeaponInfo>& weapon_list(Engine& engine);
const WeaponInfo* find_weapon(Engine& engine, std::string_view name);
TextParams load_weapon_params(Engine& engine, const WeaponInfo& info);
void apply_weapon_params(Engine& engine, Weapon& weapon, Player& player, std::string_view name);
std::string weapon_anim_class(std::string_view type);
