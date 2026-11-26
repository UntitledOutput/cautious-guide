#include "game/states/match_scene.hpp"

#include "animation/animation_system.hpp"
#include "animation/animator.hpp"
#include "animation/pose.hpp"
#include "core/engine.hpp"
#include "core/profiler.hpp"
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
#include "game/states/lobby_scene.hpp"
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
#include <array>
#include <chrono>
#include <cmath>
#include <future>
#include <string>

namespace
{
    constexpr float preview_seconds = 1.6f;
    constexpr float results_auto_leave_seconds = 4.0f;
    constexpr float spawn_spacing = 10.0f;

    std::vector<RosterEntry> default_roster(const SplatGame& game)
    {
        std::vector<RosterEntry> out;
        for (int i = 0; i < 8; ++i)
        {
            RosterEntry e;
            e.local = i == 0;
            e.team = i % 2;
            e.name = e.local ? game.config_or("name", "You") : "Player " + std::to_string(i + 1);
            out.push_back(e);
        }
        return out;
    }

    const MapObject* team_spawn(const MapScene& mapScene, int team)
    {
        const auto spawns = mapScene.objects_named("RespawnPos");
        for (const MapObject* o : spawns)
            if (o->team == team)
                return o;
        if (!spawns.empty())
            return spawns[size_t(team) % spawns.size()];
        return nullptr;
    }
}

void MatchScene::spawn_teams(SplatGame& game, Engine& engine, const MapScene& mapScene, ecs::Entity cameraEntity)
{
    auto& w = engine.world();
    if (game.roster.empty())
        game.roster = default_roster(game);

    const TeamColors tc = load_team_colors(engine, "Vss_Regular_PinkOrange");
    std::array<int, 2> slot{0, 0};
    for (const RosterEntry& entry : game.roster)
    {
        const int team = std::clamp(entry.team, 0, 1);
        const ecs::Entity plr = setup_player(game, engine, entry.local, team);
        w.get<Player>(plr).name = entry.name;
        if (entry.local)
        {
            localTeam = team;
            w.get<PlayerCamera>(cameraEntity).player = plr;
        }

        if (const MapObject* spawn = team_spawn(mapScene, team))
        {
            const float yaw = spawn->rotationDeg.y * 0.01745329f;
            const math::vec3 right{std::cos(yaw), 0.0f, -std::sin(yaw)};
            const int k = slot[size_t(team)]++;
            const float side = (float(k) - 1.5f) * spawn_spacing;
            auto& t = w.get<scene::Transform>(plr);
            t.position = spawn->position + right * side;
            t.rotation = math::angle_axis(yaw, {0.0f, 1.0f, 0.0f});
            scene::snap_interpolation(w, plr);
            if (entry.local)
                w.get<PlayerCamera>(cameraEntity).angle = yaw + 3.14159265f;
        }

        ui::NameTagTarget tag;
        tag.entity = plr;
        tag.name = ui::to_u16(entry.name);
        tag.color = team == 0 ? tc.a : tc.b;
        nameTargets.push_back(tag);
    }
}

void MatchScene::lock_players(Engine& engine, bool locked)
{
    engine.world().view<Player>().each([locked](ecs::Entity, Player& p) { p.inputLocked = locked; });
}

void MatchScene::on_enter(GameCtrl& game, Engine& engine)
{
    GameState::on_enter(game, engine);

    engine.physics().events().clear();
    engine.input().set_mouse_captured(true);

    auto& game_ = dynamic_cast<SplatGame&>(game);
    game_.overlay->cover_now(true);

    u32 inkSeed = 1;
    if (auto it = game_.config.find("ink_seed"); it != game_.config.end())
        inkSeed = u32(std::stoul(it->second));
    game_.seed_ink(inkSeed);

    const TeamColors tc = load_team_colors(engine, "Vss_Regular_PinkOrange");
    game_.paint->paintColors[0] = tc.a;
    game_.paint->paintColors[1] = tc.b;
    game_.paint->paintColors[3] = tc.neutral;

    mapName = game_.config_or("map", "");
    holdOpening = false;
    loadedMap = {};
    nameTargets.clear();
    cameraEntity = ecs::null_entity;
    loadStep = 0;
    phase = Phase::Loading;
    phaseTime = 0.0f;
    loader = std::async(std::launch::async,
                        [&engine, name = mapName]
                        {
                            MapPrefetch data = prefetch_map(engine, name);
                            warm_player_packs(engine);
                            return data;
                        });
}

void MatchScene::update_loading(SplatGame& game, Engine& engine)
{
    switch (loadStep)
    {
        case 0:
        {
            if (loader.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                return;
            MapPrefetch data = loader.get();
            prof::Scope scope("load_commit_map");
            cameraEntity = engine.world().create();
            engine.world().add<graphics::Camera>(cameraEntity);
            engine.world().add<scene::Transform>(cameraEntity);
            engine.world().add<PlayerCamera>(cameraEntity);
            auto& gc = engine.world().get<graphics::Camera>(cameraEntity);
            gc.fov = 55.f;
            gc.z_near = 2.f;
            gc.z_far = 20000.f;

            mapEntity = engine.world().create();
            loadedMap = setup_map(engine, mapEntity, *game.paint, std::move(data));
            stage = std::move(loadedMap.resources);
            loadedMap.resources = {};
            ++loadStep;
            return;
        }
        case 1:
        {
            prof::Scope scope("load_commit_players");
            nameTargets.clear();
            spawn_teams(game, engine, loadedMap, cameraEntity);
            lock_players(engine, true);
            ++loadStep;
            return;
        }
        default:
            finish_loading(game, engine);
            return;
    }
}

void MatchScene::finish_loading(SplatGame& game_, Engine& engine)
{
    prof::Scope scope("load_commit_ui");
    engine.systems().add(core::Phase::FixedUpdate, core::order::gameplay, "player_movement",
                         [](Engine& e, float dt) { update_player_movement(e, dt); });
    engine.systems().add(core::Phase::FixedUpdate, core::order::fx, "particles",
                         [&game_](Engine& e, float dt) { game_.particles->simulate(e.world(), e.physics(), dt); });

    matchSeconds = std::max(1.0f, std::stof(game_.config_or("match_seconds", "180")));
    timeLeft = matchSeconds;
    hudInput.secondsLeft = timeLeft;

    hud = std::make_unique<ui::MatchHud>(*game_.ui);
    intro = std::make_unique<ui::MatchIntro>(*game_.ui, stage_label(mapName), "cRegular", "cPnt");
    intro->set_name_tags(*game_.ui, nameTargets);
    result.reset();

    introCameras = std::move(loadedMap.sceneCameras);
    loadedMap = {};
    const char* preferred = localTeam == 0 ? "StageInDemo_A" : "StageInDemo_B";
    const graphics::CameraAnimData* chosen = nullptr;
    for (const auto& c : introCameras)
        if (c.name == preferred || (!chosen && c.name.starts_with("StageInDemo")))
            chosen = &c;
    introPlaying = chosen != nullptr;
    introSeconds = chosen ? float(chosen->frameCount) / 60.0f : 0.0f;
    if (chosen)
        play_scene_camera(engine, *chosen, 1.0f, true);

    sinceLoad = 0.0f;
    joinTimeout = std::max(0.0f, std::stof(game_.config_or("join_timeout", "20")));
    remoteReadySeconds = std::max(0.0f, std::stof(game_.config_or("remote_ready_seconds", "0")));
    allowIntroSkip = game_.config_or("allow_intro_skip", "0") == "1";
    for (RosterEntry& entry : game_.roster)
        entry.ready = entry.local;

    phase = Phase::Intro;
    phaseTime = 0.0f;
    intro->show_standby();
    intro->show_name_tags();
    game_.overlay->reveal();
}

void MatchScene::on_exit(GameCtrl& game, Engine& engine)
{
    if (loader.valid())
    {
        try
        {
            MapPrefetch pending = loader.get();
            release_stage(engine, pending.scene.resources);
        }
        catch (const std::exception&)
        {
        }
    }
    loadedMap = {};
    hud.reset();
    intro.reset();
    result.reset();
    introCameras.clear();
    introPlaying = false;
    nameTargets.clear();
    engine.regen_world();
    release_stage(engine, stage);
}

void MatchScene::end_intro(Engine& engine)
{
    if (introPlaying)
        stop_scene_camera(engine);
    introPlaying = false;
    if (intro)
        intro->hide_standby();
    phase = Phase::Preview;
    phaseTime = 0.0f;
}

void MatchScene::show_results(SplatGame& game, Engine& engine)
{
    float own = 0.0f, other = 0.0f;
    if (fx::PaintableObject* target = game.paint->resolvePaintable(mapEntity))
    {
        const fx::TurfCount turf = game.paint->count_turf(*target);
        own = turf.share(localTeam);
        other = turf.share(1 - localTeam);
    }
    result = std::make_unique<ui::MatchResult>(*game.ui, own >= other, own, other);
    phase = Phase::Results;
    phaseTime = 0.0f;
}

void MatchScene::update_readiness(SplatGame& game, float delta)
{
    sinceLoad += delta;
    for (RosterEntry& entry : game.roster)
        if (!entry.local && !entry.ready && sinceLoad >= remoteReadySeconds)
            entry.ready = true;
}

bool MatchScene::players_ready(const SplatGame& game) const
{
    for (const RosterEntry& entry : game.roster)
        if (!entry.ready)
            return false;
    return true;
}

void MatchScene::update_flow(SplatGame& game, Engine& engine, float delta)
{
    phaseTime += delta;
    update_readiness(game, delta);
    const bool confirm = engine.input().key_press(SDL_SCANCODE_RETURN);

    switch (phase)
    {
        case Phase::Intro:
        {
            if (!game.overlay->clear())
                break;
            const bool flyoverDone =
                !introPlaying || !scene_camera_active(engine) || phaseTime >= introSeconds + 0.5f;
            if (flyoverDone && intro)
                intro->hide_standby();
            const bool timedOut = joinTimeout > 0.0f && sinceLoad >= joinTimeout;
            const bool waiting = holdOpening || (!players_ready(game) && !timedOut);
            if ((flyoverDone && !waiting) || (allowIntroSkip && confirm))
                end_intro(engine);
            break;
        }
        case Phase::Preview:
            if (phaseTime >= preview_seconds)
            {
                if (intro)
                    intro->hide_name_tags();
                if (hud)
                    hud->start_countdown();
                phase = Phase::Countdown;
                phaseTime = 0.0f;
            }
            break;
        case Phase::Countdown:
            if (!hud || hud->go_started())
            {
                lock_players(engine, false);
                if (hud)
                    hud->show();
                phase = Phase::Playing;
                phaseTime = 0.0f;
            }
            break;
        case Phase::Playing:
            timeLeft = std::max(0.0f, timeLeft - delta);
            if (engine.input().key_press(SDL_SCANCODE_F3))
                timeLeft = std::min(timeLeft, 11.0f);
            if (timeLeft <= 0.0f)
            {
                lock_players(engine, true);
                if (hud)
                    hud->start_finish();
                phase = Phase::Finishing;
                phaseTime = 0.0f;
            }
            break;
        case Phase::Finishing:
            if (!hud || hud->finish_done())
                show_results(game, engine);
            break;
        case Phase::Results:
            if (result)
                result->update(delta);
            if (result && result->settled() && (confirm || phaseTime >= results_auto_leave_seconds + 5.5f))
            {
                game.overlay->cover(true, std::stof(game.config_or("loading_hold", "1.5")));
                phase = Phase::Leaving;
            }
            break;
        case Phase::Leaving:
            if (result)
                result->update(delta);
            if (game.overlay->covered())
                game.load_new_state(std::make_unique<LobbyScene>());
            break;
    }
    hudInput.secondsLeft = timeLeft;
}

void MatchScene::on_update(GameCtrl& game, Engine& engine, float delta)
{
    GameState::on_update(game, engine, delta);
    auto& game_ = dynamic_cast<SplatGame&>(game);
    if (phase == Phase::Loading)
    {
        update_loading(game_, engine);
        return;
    }
    if (engine.input().key_press(SDL_SCANCODE_ESCAPE))
        engine.input().toggle_mouse_captured();

    if (engine.input().key_press(SDL_SCANCODE_F1))
    {
        auto& w = engine.world();
        auto cam = w.view<graphics::Camera>().first();
        if (cam != ecs::null_entity)
        {
            if (w.contains<FreeCam>(cam))
            {
                w.remove<FreeCam>(cam);
                engine.input().set_mouse_captured(true);
            }
            else
                w.add<FreeCam>(cam);
        }
    }

    free_cam(engine, delta);
    {
        prof::Scope scope("update_player");
        update_player(engine, game_, delta);
    }
    {
        prof::Scope scope("animators");
        animation::run_animators(engine.world(), engine.models(), delta);
    }
    {
        prof::Scope scope("material_anims");
        animation::run_material_anims(engine.world(), engine.models(), engine.renderer(), delta);
    }
    {
        prof::Scope scope("aim_and_hair");
        apply_player_aim(engine, delta);
        apply_player_hair(engine, delta);
    }
    {
        prof::Scope scope("follow_poses");
        animation::follow_poses(engine.world(), engine.models());
    }
    {
        prof::Scope scope("weapons");
        update_player_weapons(engine, game_, delta);
    }

    update_flow(game_, engine, delta);
    apply_scene_camera(engine, delta);

    graphics::update_camera(engine);

    {
        prof::Scope scope("ui_update");
        if (hud)
            hud->update(delta, hudInput);
        if (intro)
            intro->update(engine, delta);
    }
    double players = 0.0;
    engine.world().view<Player>().each([&](ecs::Entity, Player&) { players += 1.0; });
    prof::Profiler::get().count("players", players);
}

void MatchScene::on_fixed_update(GameCtrl& game, Engine& engine, float delta) {}

void MatchScene::on_render(GameCtrl& game, Engine& engine, float delta)
{
    if (phase == Phase::Loading)
        return;
    {
        prof::Scope scope("world_transforms");
        scene::update_world_transforms(engine.world(), engine.models(), engine.tick_alpha());
    }
    capture_env_probes(engine);

    auto& game_ = dynamic_cast<SplatGame&>(game);
    auto focusEntity = engine.world().view<Player>().first();
    {
        prof::Scope scope("player_materials");
        update_player_materials(engine, game_);
    }
    auto& w = engine.world();
    const auto camEntity = w.view<PlayerCamera>().first();
    const auto* pc = w.try_get<PlayerCamera>(camEntity);
    const auto* focusT = pc ? w.try_get<scene::Transform>(pc->player) : nullptr;
    const math::vec3 focusPos = focusT ? focusT->position : math::vec3{};
    update_scene_fx(engine, focusPos);
    {
        prof::Scope scope("sun_shadows");
        update_sun_shadows(engine, focusPos);
    }

    {
        prof::Scope scope("submit_models");
        scene::render_models(engine.world(), engine.models(), engine.renderer());
    }

    auto& particles = *dynamic_cast<SplatGame&>(game).particles;
    {
        prof::Scope scope("particles_submit");
        particles.flush(engine.world(), frameDt);
    }
    {
        prof::Scope scope("paint_submit");
        game_.paint->flush(engine.world(), engine.physics());
    }

    draw_tweak_window(game_, engine);

    prof::Scope uiScope("ui_submit");
    if (intro)
        intro->draw(engine.renderer());
    if (hud && phase != Phase::Results && phase != Phase::Leaving)
        hud->draw(engine.renderer());
    if (result)
        result->draw(engine.renderer());
}
