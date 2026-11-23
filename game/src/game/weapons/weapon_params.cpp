#include "game/weapons/weapon_params.hpp"

#include "formats/bfres/bfres_file.hpp"
#include "formats/byaml.hpp"
#include "formats/sarc.hpp"
#include "game/player/player.hpp"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    const SarcFile* static_file(Engine& engine, const std::string& path)
    {
        auto statics = static_cast<SarcArchive*>(engine.filesystem().read_file_auto("G:/Pack/Static.pack"));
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
        w.arcName = std::string(n["ArcName"].as_string());

        const size_t a = w.name.find('_');
        const size_t b = a == std::string::npos ? std::string::npos : w.name.find('_', a + 1);
        const std::string variant = a == std::string::npos
                                        ? w.name
                                        : w.name.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1);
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
    const float len = gWeaponScale.speed * gWeaponScale.distance / kGameFps;

    if (weapon.type == "Shot" || weapon.type == "Gatling")
    {
        weapon.shootCooldown =
            std::max(1, p.get_int("mRepeatFrame", 5)) / kGameFps / std::max(gWeaponScale.fireRate, 0.01f);
        weapon.particleSpeed = p.get_float("mInitVel", 22.0f) * gWeaponScale.speed;
        weapon.spreadDeg = p.get_float("mDegRandom", 12.0f) * gWeaponScale.spread;
        weapon.spreadJumpDeg = p.get_float("mDegJumpRandom", 18.0f) * gWeaponScale.spread;
        weapon.straightTime = p.get_int("mStraightFrame", 3) / kGameFps * gWeaponScale.straightTime;
        weapon.particleSize = p.get_float("mDrawRadius", 2.5f) * (gWeaponScale.particleSize / 2.5f);
        weapon.inkPaintSize = p.get_float("mPaintNearRadius", 21.0f) * (gWeaponScale.paintSize / 21.0f);
        weapon.particleGravity = gWeaponScale.gravity;
        weapon.lifetime = gWeaponScale.lifetime;
    }
    else if (weapon.type == "Charge")
    {
        weapon.chargeMinTime = p.get_int("mMinChargeFrame", 8) / kGameFps * gWeaponScale.chargeTime;
        weapon.chargeMaxTime = p.get_int("mMaxChargeFrame", 60) / kGameFps * gWeaponScale.chargeTime;
        weapon.chargeSpeedLow = p.get_float("mInitVelL", 10.0f) * gWeaponScale.speed;
        weapon.chargeSpeedHigh = p.get_float("mInitVelH", 20.0f) * gWeaponScale.speed;
        weapon.chargeSpeedFull = p.get_float("mInitVelF", 30.0f) * gWeaponScale.speed;
        weapon.particleSize = gWeaponScale.particleSize;
        weapon.inkPaintSize = p.get_float("mMaxChargeSplashPaintRadius", 21.0f) * (gWeaponScale.paintSize / 21.0f);
        weapon.chargeRangeMin = p.get_float("mMinDistance", 90.0f) * len * gWeaponScale.chargeRange;
        weapon.chargeRangeMax = p.get_float("mMaxDistance", 200.0f) * len * gWeaponScale.chargeRange;
        weapon.chargeRangeFull = p.get_float("mFullChargeDistance", 260.0f) * len * gWeaponScale.chargeRange;
        weapon.chargeMoveScale = p.get_float("mVelGnd_DownRt", 0.2f) * gWeaponScale.chargeMoveScale;
        weapon.chargeTrailSize = weapon.inkPaintSize * gWeaponScale.chargeTrailSize;
        weapon.chargeTrailSpacing = gWeaponScale.chargeTrailSpacing * len;
        weapon.straightTime = 0.0f;
        weapon.particleGravity = 0.0f;
    }
    else if (weapon.type == "Roller")
    {
        weapon.rollerHalfWidth = p.get_float("mCorePaintWidthHalf", 10.0f) * len * gWeaponScale.rollerWidth;
        weapon.rollerStampSize =
            p.get_float("mCorePaintWidthHalf", 10.0f) * gWeaponScale.rollerStampSize * (gWeaponScale.paintSize / 21.0f);
        weapon.splashCount = std::max(1, int(std::lround(p.get_int("mSplashNum", 10) * gWeaponScale.splashCount)));
        weapon.splashSpeed = p.get_float("mSplashInitSpeedBase", 10.0f) * gWeaponScale.speed * gWeaponScale.splashSpeed;
        weapon.splashDeg = p.get_float("mSplashDeg", 30.0f) * gWeaponScale.splashSpread;
        weapon.flickCooldown = p.get_int("mSwingLiftFrame", 20) / kGameFps * gWeaponScale.flickCooldown;
        weapon.particleSize = gWeaponScale.particleSize;
        weapon.inkPaintSize = p.get_float("mSplashPaintNearR", 21.0f) * (gWeaponScale.paintSize / 21.0f);
        weapon.straightTime = p.get_int("mSplashStraightFrame", 0) / kGameFps * gWeaponScale.straightTime;
        weapon.particleGravity = gWeaponScale.gravity;
        weapon.lifetime = gWeaponScale.lifetime;
    }

    weapon.rollerLanes = std::max(1, gWeaponScale.rollerLanes);
    weapon.paintRayDepth = gWeaponScale.paintRayDepth;
    weapon.fireMoveSpeed = p.find("mMoveSpeed")
                               ? p.get_float("mMoveSpeed") * gWeaponScale.speed * gWeaponScale.fireMoveSpeed
                               : player.runSpeed;
    player.moveSpeed = player.runSpeed;
}
