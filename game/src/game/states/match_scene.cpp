#include "game/states/match_scene.hpp"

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
#include "game/weapons/weapon_params.hpp"
#include "graphics/camera.hpp"
#include "graphics/primitive.hpp"
#include "physics/world.hpp"
#include "scene/hierarchy.hpp"
#include "scene/render_system.hpp"
#include "scene/transform_system.hpp"

#include <imgui.h>
#include <SDL.h>

#include <string>

void MatchScene::on_enter(GameCtrl& game, Engine& engine)
{
    GameState::on_enter(game, engine);

    engine.physics().events().clear();
    engine.input().set_mouse_captured(true);

    auto& game_ = dynamic_cast<SplatGame&>(game);

    u32 inkSeed = 1;
    if (auto it = game_.config.find("ink_seed"); it != game_.config.end())
        inkSeed = u32(std::stoul(it->second));
    game_.seed_ink(inkSeed);

    const TeamColors tc = load_team_colors(engine, "Vss_Regular_PinkOrange");
    game_.paint->paintColors[0] = tc.a;
    game_.paint->paintColors[1] = tc.b;
    game_.paint->paintColors[3] = tc.neutral;

    auto cam = engine.world().create();
    engine.world().add<graphics::Camera>(cam);
    engine.world().add<scene::Transform>(cam);
    auto& playerCamera = engine.world().add<PlayerCamera>(cam);
    auto& gc = engine.world().get<graphics::Camera>(cam);
    gc.fov = 55.f;
    gc.z_near = 2.f;
    gc.z_far = 20000.f;

    auto plr = setup_player(game_, engine);



    engine.world().get<PlayerCamera>(cam).player = plr;

    auto map = engine.world().create();
    auto mapScene = setup_map(engine, map, *game_.paint, game_.config["map"]);
    stage = std::move(mapScene.resources);

    if (mapScene.objects_named("RespawnPos").size() > 0)
    {
        engine.world().get<scene::Transform>(plr).position = mapScene.objects_named("RespawnPos")[0]->position;
        scene::snap_interpolation(engine.world(), plr);
    }

    engine.systems().add(core::Phase::FixedUpdate, core::order::gameplay, "player_movement",
                         [](Engine& e, float dt) { update_player_movement(e, dt); });
    engine.systems().add(core::Phase::FixedUpdate, core::order::fx, "particles",
                         [&game_](Engine& e, float dt) { game_.particles->simulate(e.world(), e.physics(), dt); });


    hud = std::make_unique<ui::MatchHud>(engine);
    introCameras = std::move(mapScene.sceneCameras);
    for (const auto& c : introCameras)
        if (c.name == "StageInDemo_A")
        {
            play_scene_camera(engine, c);
            introPlaying = true;
        }
    if (!introPlaying && hud)
        hud->start_countdown();
}

void MatchScene::on_exit(GameCtrl& game, Engine& engine)
{
    hud.reset();
    introCameras.clear();
    introPlaying = false;
    engine.regen_world();
    release_stage(engine, stage);
}

void MatchScene::on_update(GameCtrl& game, Engine& engine, float delta)
{
    GameState::on_update(game, engine, delta);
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
    update_player(engine, dynamic_cast<SplatGame&>(game), delta);
    animation::run_animators(engine.world(), engine.models(), delta);
    animation::run_material_anims(engine.world(), engine.models(), engine.renderer(), delta);
    apply_player_aim(engine, delta);
    apply_player_hair(engine, delta);
    animation::follow_poses(engine.world(), engine.models());
    update_player_weapons(engine, dynamic_cast<SplatGame&>(game), delta);

    if (introPlaying && engine.input().key_press(SDL_SCANCODE_RETURN))
        stop_scene_camera(engine);
    apply_scene_camera(engine, delta);
    if (introPlaying && !scene_camera_active(engine))
    {
        introPlaying = false;
        if (hud)
            hud->start_countdown();
    }

    graphics::update_camera(engine);

    if (hud)
        hud->update(delta, hudInput);
}

void MatchScene::on_fixed_update(GameCtrl& game, Engine& engine, float delta) {}

void MatchScene::on_render(GameCtrl& game, Engine& engine, float delta)
{
    scene::update_world_transforms(engine.world(), engine.models(), engine.tick_alpha());
    capture_env_probes(engine);

    auto& game_ = dynamic_cast<SplatGame&>(game);
    auto focusEntity = engine.world().view<Player>().first();
    update_player_materials(engine, game_);
    auto& w = engine.world();
    const auto camEntity = w.view<PlayerCamera>().first();
    const auto* pc = w.try_get<PlayerCamera>(camEntity);
    const auto* focusT = pc ? w.try_get<scene::Transform>(pc->player) : nullptr;
    const math::vec3 focusPos = focusT ? focusT->position : math::vec3{};
    update_scene_fx(engine, focusPos);
    update_sun_shadows(engine, focusPos);

    scene::render_models(engine.world(), engine.models(), engine.renderer());

    auto& particles = *dynamic_cast<SplatGame&>(game).particles;
    particles.flush(engine.world(), frameDt);
    game_.paint->flush(engine.world(), engine.physics());
    debug::updateDebugMenu(engine, frameDt);

    draw_tweak_window(game_, engine);

    if (hud)
        hud->draw(engine.renderer());
}
