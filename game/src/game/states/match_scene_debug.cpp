#include "animation/animation_system.hpp"
#include "animation/animator.hpp"
#include "animation/pose.hpp"
#include "core/engine.hpp"
#include "core/strings.hpp"
#include "debug/debug_ui.hpp"
#include "formats/bfres/bfres_file.hpp"
#include "formats/sarc.hpp"
#include "fx/particle.hpp"
#include "game/free_cam.hpp"
#include "game/game.hpp"
#include "game/map/map.hpp"
#include "game/paint.hpp"
#include "game/player/player.hpp"
#include "game/player/player_loadout.hpp"
#include "game/states/game_state.hpp"
#include "game/states/match_scene.hpp"
#include "game/weapons/weapon_params.hpp"
#include "graphics/camera.hpp"
#include "graphics/primitive.hpp"
#include "physics/world.hpp"
#include "scene/hierarchy.hpp"
#include "scene/render_system.hpp"
#include "scene/transform_system.hpp"

#include <imgui.h>
#include <SDL.h>

#include <algorithm>

void MatchScene::draw_tweak_window(SplatGame& game_, Engine& engine)
{
    auto& w = engine.world();
    const auto camEntity = w.view<PlayerCamera>().first();
    const auto* pc = w.try_get<PlayerCamera>(camEntity);
    auto* player = w.try_get<Player>(pc ? pc->player : ecs::null_entity);

    ImGui::Begin("value tweaking");

    const int texCount = int(engine.renderer().texture_count());
    ImGui::SliderInt("texture index", &debugImage, 0, std::max(0, texCount - 1));
    if (const std::uint64_t tex = engine.renderer().imgui_texture(u32(debugImage)))
        ImGui::Image(ImTextureRef(ImTextureID(tex)), ImVec2(100, 100));

    if (auto* fc = w.try_get<FreeCam>(camEntity))
    {
        ImGui::Checkbox("follow cemu", &fc->followCemu);
        ImGui::SameLine();
        ImGui::TextUnformatted(fc->followCemu ? (fc->cemuConnected ? "connected" : "waiting for cemu") : "");
        ImGui::Checkbox("move player to cemu", &fc->mirrorPlayer);
    }

    if  (player && ImGui::CollapsingHeader("player"))
    {
        ImGui::DragFloat("run speed", &player->runSpeed);
        ImGui::DragFloat("jump", &player->jumpSpeed);
        ImGui::DragFloat("grav", &player->gravity);
        ImGui::DragInt("skin index", &player->skinIndex, 0.1f, 0.0f, 7.0f);
        ImGui::DragInt("eye index", &player->eyeIndex, 0.1f, 0.0f, 7.0f);

        ImGui::SliderFloat("special", &hudInput.special, 0.0f, 1.0f);
        if (hud && ImGui::Button("countdown"))
            hud->start_countdown();
    }

    if (camEntity != ecs::null_entity && ImGui::CollapsingHeader("player camera"))
    {
        auto& pc = engine.world().get<PlayerCamera>(camEntity);
        auto& gc = engine.world().get<graphics::Camera>(camEntity);
        ImGui::DragFloat("pivot height", &pc.pivotHeight, 0.1f);
        ImGui::DragFloat("pitch up", &pc.pitchUp, 0.5f, -89.f, 0.f);
        ImGui::DragFloat("pitch down", &pc.pitchDown, 0.5f, 0.f, 89.f);
        ImGui::DragFloat("look ahead", &pc.lookAhead, 0.1f);
        ImGui::DragFloat("distance scale", &pc.distanceScale, 0.01f);
        ImGui::DragFloat("fov", &gc.fov, 0.1f, 20.f, 110.f);
        ImGui::SliderFloat("yValue", &pc.yValue, 0.f, 1.f);
        ImGui::DragFloat("sensitivity", &pc.sensitivity, 0.01f);
        ImGui::DragFloat("mouse scale", &pc.mouseScale);
    }

    if (ImGui::CollapsingHeader("chara lighting"))
    {
        auto& r = engine.renderer();
        graphics::SceneLighting sl = r.scene_lighting();
        bool changed = false;

        changed |= ImGui::DragFloat3("sun color", &sl.sunColor.x, 0.01f);
        ImGui::TextDisabled("target 3.52 3.52 2.80");
        changed |= ImGui::DragFloat3("sun dir", &sl.sunDirection.x, 0.01f);
        ImGui::TextDisabled("target 0.37 0.71 -0.60 (or negated)");

        changed |= ImGui::DragFloat3("chara sky", &sl.charaSkyColor.x, 0.005f);
        ImGui::TextDisabled("target 0.315 0.366 0.231");
        changed |= ImGui::DragFloat3("chara ground", &sl.charaGroundColor.x, 0.005f);
        ImGui::TextDisabled("target 0.270 0.164 0.053");
        changed |= ImGui::DragFloat3("chara hemi dir", &sl.charaHemiDir.x, 0.01f);
        ImGui::TextDisabled("target 0.01 0.89 -0.45");

        changed |= ImGui::DragFloat("ambient scale (postParams.z)", &sl.postParams.z, 0.01f);
        ImGui::TextDisabled("target 1.0");

        changed |= ImGui::DragFloat("sun intensity", &sl.sunColor.w);

        if (changed)
            r.set_scene_lighting(sl);
    }

    if (ImGui::CollapsingHeader("exposure"))
    {
        auto& ps = engine.renderer().post_settings();
        ImGui::Checkbox("auto", &ps.autoExposure);
        ImGui::DragFloat("fixed exposure", &ps.exposure, 0.01f, 0.05f, 8.0f);
        ImGui::DragFloat("min", &ps.exposureMin, 0.01f, 0.05f, 8.0f);
        ImGui::DragFloat("max", &ps.exposureMax, 0.01f, 0.05f, 8.0f);
    }

    if (ImGui::CollapsingHeader("team colors"))
    {
        static const char* sets[] = {"Vss_Regular_OrangeBlue_Default",
                                     "Vss_Regular_PinkOrange",
                                     "Vss_Regular_PinkBlue",
                                     "Vss_Regular_PinkGreen",
                                     "Vss_Regular_BlueLime",
                                     "Vss_Regular_GreenPurple",
                                     "Vss_Regular_LightBlueDarkBlue",
                                     "Vss_Regular_LightBlueYellow",
                                     "Vss_Regular_TurquoiseOrange",
                                     "Vss_Gachi_YellowLilac_Default",
                                     "Vss_Gachi_DarkblueYellow",
                                     "Vss_Gachi_GreenMazenta",
                                     "Vss_Gachi_GreenOrange",
                                     "Vss_Gachi_LightgreenBlue",
                                     "Vss_Gachi_LumigreenPurple",
                                     "Vss_Gachi_SodaPink",
                                     "Vss_Option_BlueOrange",
                                     "Msn_Green_Default",
                                     "Msn_DarkBlue",
                                     "Msn_Lilac",
                                     "Msn_LumiGreen",
                                     "Msn_Marigold",
                                     "Msn_MothGreen",
                                     "Msn_NightLumiGreen",
                                     "Msn_NightMarigold",
                                     "Msn_Option_Yellow",
                                     "Msn_Orange",
                                     "Msn_Soda",
                                     "Msn_Turquoise",
                                     "Msn_Yellow",
                                     "Tut_Enemy"};
        static int current = 0;
        if (ImGui::Combo("set", &current, sets, IM_ARRAYSIZE(sets)))
        {
            const TeamColors tc = load_team_colors(engine, sets[current]);
            game_.paint->paintColors[0] = tc.a;
            game_.paint->paintColors[1] = tc.b;
            game_.paint->paintColors[3] = tc.neutral;
        }
    }

    if (ImGui::CollapsingHeader("ink stain"))
    {
        engine.world().view<Player>().each(
            [&](ecs::Entity, Player& p)
            {
                if (ImGui::Button("splat"))
                    p.stainAmount = 1.0f;
                ImGui::SliderFloat("amount", &p.stainAmount, 0.0f, 1.0f);
                ImGui::DragFloat("fade time", &p.stainFadeTime, 0.05f, 0.0f, 20.0f);
            });
    }

    if (ImGui::CollapsingHeader("weapon"))
    {
        engine.world().view<Weapon>().each(
            [&](ecs::Entity, Weapon& w)
            {
                ImGui::PushID(&w);
                ImGui::DragFloat("particle speed", &w.particleSpeed, 1.0f, 0.0f, 5000.0f);
                ImGui::DragFloat("particle size", &w.particleSize, 0.01f, 0.01f, 20.0f);
                ImGui::DragFloat("paint size", &w.inkPaintSize, 0.01f, 0.01f, 50.0f);
                ImGui::DragFloat("shoot cooldown", &w.shootCooldown, 0.001f, 0.0f, 2.0f);
                ImGui::DragInt("shots per burst", &w.shootCount, 0.1f, 1, 32);
                ImGui::DragFloat("aim range", &w.aimRange, 1.0f, 0.0f, 2000.0f);
                ImGui::DragFloat("drag", &w.particleDrag, 0.01f, 0.0f, 20.0f);
                ImGui::DragFloat("gravity", &w.particleGravity, 0.1f, -2000.0f, 0.0f);
                ImGui::Separator();
                ImGui::PopID();
            });
    }

    if (ImGui::CollapsingHeader("hair physics"))
    {
        engine.world().view<Player>().each(
            [&](ecs::Entity, Player& p)
            {
                ImGui::Checkbox("enabled", &p.hair.enabled);
                ImGui::DragFloat("stiffness", &p.hair.stiffness, 0.1f, 0.0f, 100.0f);
                ImGui::DragFloat("damping", &p.hair.damping, 0.005f, 0.0f, 1.0f);
                ImGui::DragFloat("gravity", &p.hair.gravity, 1.0f, 0.0f, 1000.0f);
            });
    }

    if (ImGui::CollapsingHeader("weapon config"))
    {
        engine.world().view<Player>().each(
            [&](ecs::Entity e, Player& p)
            {
                auto* w = engine.world().try_get<Weapon>(p.weapon);
                if (!w)
                    return;
                ImGui::PushID(&p);
                if (ImGui::BeginCombo("weapon selector", w->infoName.c_str()))
                {
                    for (const WeaponInfo& info : weapon_list(engine))
                        if (ImGui::Selectable((info.name + " (" + info.type + ")").c_str(), info.name == w->infoName))
                        {
                            switch_weapon(engine, e, info.name);
                        }
                    ImGui::EndCombo();
                }
                ImGui::Text("%s held=%d speed=%.1f", w->type.c_str(), int(p.shooting), p.moveSpeed);
                ImGui::DragFloat("run speed", &p.runSpeed, 0.1f, 1.0f, 500.0f);

                bool changed = false;
                WeaponUnitScale& s = gWeaponScale;
                if (ImGui::TreeNode("units"))
                {
                    changed |= ImGui::DragFloat("speed scale", &s.speed, 0.5f, 1.0f, 500.0f);
                    changed |= ImGui::DragFloat("distance scale", &s.distance, 0.01f, 0.01f, 20.0f);
                    changed |= ImGui::DragFloat("particle size (Jr. ref)", &s.particleSize, 0.01f, 0.01f, 20.0f);
                    changed |= ImGui::DragFloat("paint size (Jr. ref)", &s.paintSize, 0.01f, 0.01f, 50.0f);
                    changed |= ImGui::DragFloat("ink gravity", &s.gravity, 10.0f, -20000.0f, 0.0f);
                    changed |= ImGui::DragFloat("paint ray depth", &s.paintRayDepth, 0.5f, 1.0f, 500.0f);
                    ImGui::TreePop();
                }
                if (ImGui::TreeNode("shooting"))
                {
                    changed |= ImGui::DragFloat("fire rate", &s.fireRate, 0.01f, 0.05f, 10.0f);
                    changed |= ImGui::DragFloat("spread", &s.spread, 0.01f, 0.0f, 5.0f);
                    changed |= ImGui::DragFloat("straight time", &s.straightTime, 0.01f, 0.0f, 10.0f);
                    changed |= ImGui::DragFloat("lifetime", &s.lifetime, 0.01f, 0.05f, 10.0f);
                    changed |= ImGui::DragFloat("firing move speed", &s.fireMoveSpeed, 0.01f, 0.0f, 5.0f);
                    ImGui::DragFloat("muzzle offset", &s.muzzleOffset, 0.1f, 0.0f, 50.0f);
                    ImGui::TreePop();
                }
                if (ImGui::TreeNode("charger"))
                {
                    changed |= ImGui::DragFloat("charge time", &s.chargeTime, 0.01f, 0.05f, 10.0f);
                    changed |= ImGui::DragFloat("charge range", &s.chargeRange, 0.01f, 0.05f, 10.0f);
                    changed |= ImGui::DragFloat("charging move scale", &s.chargeMoveScale, 0.01f, 0.0f, 5.0f);
                    changed |= ImGui::DragFloat("trail size", &s.chargeTrailSize, 0.01f, 0.01f, 5.0f);
                    changed |= ImGui::DragFloat("trail spacing", &s.chargeTrailSpacing, 0.1f, 1.0f, 200.0f);
                    ImGui::TreePop();
                }
                if (ImGui::TreeNode("roller"))
                {
                    changed |= ImGui::DragFloat("width", &s.rollerWidth, 0.01f, 0.05f, 10.0f);
                    changed |= ImGui::DragFloat("stamp size", &s.rollerStampSize, 0.01f, 0.01f, 10.0f);
                    changed |= ImGui::DragInt("lanes", &s.rollerLanes, 0.1f, 1, 16);
                    ImGui::DragFloat("paint rate", &s.rollerRate, 0.5f, 1.0f, 240.0f);
                    ImGui::DragFloat("forward offset", &s.rollerForward, 0.1f, -50.0f, 50.0f);
                    ImGui::DragFloat("height offset", &s.rollerHeight, 0.1f, 0.0f, 50.0f);
                    changed |= ImGui::DragFloat("flick count", &s.splashCount, 0.01f, 0.05f, 10.0f);
                    changed |= ImGui::DragFloat("flick speed", &s.splashSpeed, 0.01f, 0.05f, 10.0f);
                    changed |= ImGui::DragFloat("flick spread", &s.splashSpread, 0.01f, 0.0f, 5.0f);
                    changed |= ImGui::DragFloat("flick cooldown", &s.flickCooldown, 0.01f, 0.05f, 10.0f);
                    ImGui::TreePop();
                }
                if (ImGui::Button("reset scales"))
                {
                    gWeaponScale = {};
                    changed = true;
                }
                if (changed)
                    apply_weapon_params(engine, *w, p, w->infoName);
                ImGui::PopID();
                ImGui::Separator();
            });
    }

    ImGui::End();
}
