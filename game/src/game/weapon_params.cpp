#include "game/weapon_params.hpp"

#include "game/components/player.hpp"
#include "loaders/bfres/sarc.hpp"
#include "loaders/byaml.hpp"

#include <algorithm>

namespace
{
    const SarcFile* static_file(Engine& engine, const std::string& path)
    {
        var statics = static_cast<SarcArchive*>(engine.filesystem().read_file_auto("G:/Pack/Static.pack"));
        return statics ? statics->find(path) : nullptr;
    }

    std::string param_prefix(std::string_view type)
    {
        if (type == "Shot")
            return "NormalShot";
        if (type == "Charge")
            return "ChargeShot";
        return std::string(type);
    }
}

const std::vector<WeaponInfo>& weapon_list(Engine& engine)
{
    static std::vector<WeaponInfo> list;
    if (!list.empty())
        return list;

    const SarcFile* file = static_file(engine, "Mush/WeaponInfo_Main.byaml");
    if (!file)
        return list;

    const ByamlNode root = load_byaml(file->data);
    for (const ByamlNode& n : root.items)
    {
        WeaponInfo w;
        w.name = std::string(n["Name"].as_string());
        w.type = std::string(n["Type"].as_string());
        w.modelName = std::string(n["ModelName"].as_string());
        w.id = n["Id"].as_int();

        const size_t a = w.name.find('_');
        const size_t b = a == std::string::npos ? std::string::npos : w.name.find('_', a + 1);
        const std::string variant =
            a == std::string::npos ? w.name : w.name.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1);
        w.paramFile = "Parameter/" + param_prefix(w.type) + variant + ".params";
        list.push_back(std::move(w));
    }
    return list;
}

const WeaponInfo* find_weapon(Engine& engine, std::string_view name)
{
    for (const WeaponInfo& w : weapon_list(engine))
        if (w.name == name)
            return &w;
    return nullptr;
}

TextParams load_weapon_params(Engine& engine, const WeaponInfo& info)
{
    const SarcFile* file = static_file(engine, info.paramFile);
    return file ? load_text_params(file->data) : TextParams{};
}

std::string weapon_anim_class(std::string_view type)
{
    if (type == "Charge")
        return "Chrg";
    if (type == "Roller")
        return "Rllr";
    if (type == "Gatling")
        return "Glng";
    if (type == "BigBall")
        return "BBll";
    return "Nrml";
}

void apply_weapon_params(Engine& engine, Weapon& weapon, Player& player, std::string_view name)
{
    const WeaponInfo* info = find_weapon(engine, name);
    if (!info)
        return;

    weapon.infoName = info->name;
    weapon.type = info->type;
    weapon.params = load_weapon_params(engine, *info);
    const TextParams& p = weapon.params;
    const float len = gWeaponScale.speed / kGameFps;

    if (weapon.type == "Shot" || weapon.type == "Gatling")
    {
        weapon.shootCooldown = std::max(1, p.get_int("mRepeatFrame", 5)) / kGameFps;
        weapon.particleSpeed = p.get_float("mInitVel", 22.0f) * gWeaponScale.speed;
        weapon.spreadDeg = p.get_float("mDegRandom", 12.0f);
        weapon.spreadJumpDeg = p.get_float("mDegJumpRandom", 18.0f);
        weapon.straightTime = p.get_int("mStraightFrame", 3) / kGameFps;
        weapon.particleSize = p.get_float("mDrawRadius", 2.5f) * (gWeaponScale.particleSize / 2.5f);
        weapon.inkPaintSize = p.get_float("mPaintNearRadius", 21.0f) * (gWeaponScale.paintSize / 21.0f);
    }
    else if (weapon.type == "Charge")
    {
        weapon.chargeMinTime = p.get_int("mMinChargeFrame", 8) / kGameFps;
        weapon.chargeMaxTime = p.get_int("mMaxChargeFrame", 60) / kGameFps;
        weapon.chargeSpeedLow = p.get_float("mInitVelL", 10.0f) * gWeaponScale.speed;
        weapon.chargeSpeedHigh = p.get_float("mInitVelH", 20.0f) * gWeaponScale.speed;
        weapon.chargeSpeedFull = p.get_float("mInitVelF", 30.0f) * gWeaponScale.speed;
        weapon.particleSize = gWeaponScale.particleSize;
        weapon.inkPaintSize = p.get_float("mMaxChargeSplashPaintRadius", 21.0f) * (gWeaponScale.paintSize / 21.0f);
    }
    else if (weapon.type == "Roller")
    {
        weapon.rollerHalfWidth = p.get_float("mCorePaintWidthHalf", 10.0f) * len;
        weapon.splashCount = std::max(1, p.get_int("mSplashNum", 10));
        weapon.splashSpeed = p.get_float("mSplashInitSpeedBase", 10.0f) * gWeaponScale.speed;
        weapon.splashDeg = p.get_float("mSplashDeg", 30.0f);
        weapon.flickCooldown = p.get_int("mSwingLiftFrame", 20) / kGameFps;
        weapon.particleSize = gWeaponScale.particleSize;
        weapon.inkPaintSize = p.get_float("mSplashPaintNearR", 21.0f) * (gWeaponScale.paintSize / 21.0f);
    }

    if (p.find("mMoveSpeed"))
        player.moveSpeed = p.get_float("mMoveSpeed") * gWeaponScale.speed;
}