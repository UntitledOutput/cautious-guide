#include "game/states/net_test_scene.hpp"

#include "animation/animation_system.hpp"
#include "core/engine.hpp"
#include "core/profiler.hpp"
#include "fx/particle.hpp"
#include "game/free_cam.hpp"
#include "game/game.hpp"
#include "game/player/player.hpp"
#include "game/player/player_loadout.hpp"
#include "graphics/camera.hpp"
#include "physics/world.hpp"
#include "scene/render_system.hpp"
#include "scene/transform_system.hpp"

#include <imgui.h>
#include <SDL.h>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace
{
    const MapObject* first_spawn(const MapScene& scene, int team)
    {
        const auto spawns = scene.objects_named("RespawnPos");
        for (const MapObject* o : spawns)
            if (o->team == team)
                return o;
        return spawns.empty() ? nullptr : spawns.front();
    }
}

void NetTestScene::on_enter(GameCtrl& game, Engine& engine)
{
    GameState::on_enter(game, engine);
    auto& game_ = dynamic_cast<SplatGame&>(game);
    game_.overlay->cover_now(true);
    engine.physics().events().clear();
    engine.input().set_mouse_captured(true);

    const TeamColors tc = load_team_colors(engine, game_.config_or("team_colors", "Vss_Regular_PinkOrange"));
    game_.paint->paintColors[0] = tc.a;
    game_.paint->paintColors[1] = tc.b;
    game_.paint->paintColors[3] = tc.neutral;
    game_.seed_ink(1);

    loaded = false;
    tick = 0;
    peers.clear();
    echoQueue.clear();
    const std::string map = game_.config_or("map", "");
    loader = std::async(std::launch::async,
                        [&engine, map]
                        {
                            MapPrefetch data = prefetch_map(engine, map);
                            warm_player_packs(engine);
                            return data;
                        });
}

void NetTestScene::on_exit(GameCtrl& game, Engine& engine)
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
    build.reset();
    loadedMap = {};
    peers.clear();
    engine.regen_world();
    release_stage(engine, stage);
}

void NetTestScene::update_loading(SplatGame& game, Engine& engine)
{
    if (!build)
    {
        if (loader.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return;
        build = std::make_unique<MapBuild>(begin_map_build(loader.get()));
        mapEntity = engine.world().create();
        return;
    }

    const auto start = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - start < std::chrono::milliseconds(6))
    {
        if (!step_map_build(engine, *game.paint, *build))
            continue;
        loadedMap = std::move(build->scene);
        stage = std::move(loadedMap.resources);
        loadedMap.resources = {};
        build.reset();
        spawn_players(game, engine);
        engine.systems().add(core::Phase::FixedUpdate, core::order::gameplay, "player_movement",
                             [](Engine& e, float dt) { update_player_movement(e, dt); });
        engine.systems().add(core::Phase::FixedUpdate, core::order::fx, "particles",
                             [&game](Engine& e, float dt) { game.particles->simulate(e.world(), e.physics(), dt); });
        engine.systems().add(core::Phase::FixedUpdate, core::order::net, "net_test",
                             [this, &game](Engine& e, float dt) { net_tick(game, e, dt); });
        loaded = true;
        game.overlay->reveal();
        return;
    }
}

void NetTestScene::spawn_players(SplatGame& game, Engine& engine)
{
    auto& w = engine.world();
    cameraEntity = w.create();
    w.add<graphics::Camera>(cameraEntity);
    w.add<scene::Transform>(cameraEntity);
    w.add<PlayerCamera>(cameraEntity);
    auto& gc = w.get<graphics::Camera>(cameraEntity);
    gc.fov = 55.f;
    gc.z_near = 2.f;
    gc.z_far = 20000.f;

    const auto place = [&](ecs::Entity e, int team, float side)
    {
        const MapObject* spawn = first_spawn(loadedMap, team);
        if (!spawn)
            return;
        const float yaw = math::radians(spawn->rotationDeg.y);
        auto& t = w.get<scene::Transform>(e);
        t.position = spawn->position + math::vec3{std::cos(yaw), 0.0f, -std::sin(yaw)} * side;
        t.rotation = math::angle_axis(yaw, {0.0f, 1.0f, 0.0f});
        scene::snap_interpolation(w, e);
        if (e == localPlayer)
            w.get<PlayerCamera>(cameraEntity).angle = yaw + 3.14159265f;
    };

    localPlayer = setup_player(game, engine, true, 0);
    w.get<Player>(localPlayer).name = game.config_or("name", "You");
    w.get<PlayerCamera>(cameraEntity).player = localPlayer;
    place(localPlayer, 0, 0.0f);

    const int ghosts = std::clamp(std::stoi(game.config_or("net_ghosts", "1")), 0, 7);
    for (int i = 0; i < ghosts; ++i)
    {
        Peer peer;
        peer.entity = setup_player(game, engine, false, 1);
        auto& p = w.get<Player>(peer.entity);
        p.name = "Peer " + std::to_string(i + 1);
        p.inputLocked = true;
        place(peer.entity, 0, echoOffset * float(i + 1));
        peers.push_back(peer);
    }
}

NetSnapshot NetTestScene::capture(Engine& engine, ecs::Entity player, u32 at) const
{
    auto& w = engine.world();
    NetSnapshot s;
    s.tick = at;
    const auto& t = w.get<scene::Transform>(player);
    const auto& p = w.get<Player>(player);
    s.position = t.position;
    s.rotation = t.rotation;
    s.horizontalVelocity = p.horizontalVelocity;
    s.verticalVelocity = p.verticalVelocity;
    s.swimming = p.swimming;
    s.shooting = p.shooting;
    return s;
}

void NetTestScene::apply(Engine& engine, ecs::Entity player, const NetSnapshot& s) const
{
    auto& w = engine.world();
    auto& t = w.get<scene::Transform>(player);
    auto& p = w.get<Player>(player);
    t.position = s.position;
    t.rotation = s.rotation;
    p.horizontalVelocity = s.horizontalVelocity;
    p.verticalVelocity = s.verticalVelocity;
    p.swimming = s.swimming;
    p.shooting = s.shooting;
}

void NetTestScene::send_snapshot(const NetSnapshot& snapshot)
{
    if (!echo)
        return;
    echoQueue.push_back(snapshot);
}

void NetTestScene::receive_snapshots(std::vector<std::pair<int, NetSnapshot>>& out)
{
    while (echo && !echoQueue.empty() && echoQueue.front().tick + u32(echoDelayTicks) <= tick)
    {
        NetSnapshot s = echoQueue.front();
        echoQueue.pop_front();
        for (int i = 0; i < int(peers.size()); ++i)
        {
            NetSnapshot copy = s;
            copy.position.x += echoOffset * float(i + 1);
            out.emplace_back(i, copy);
        }
    }
}

void NetTestScene::net_tick(SplatGame& game, Engine& engine, float dt)
{
    ++tick;
    if (localPlayer == ecs::null_entity)
        return;
    send_snapshot(capture(engine, localPlayer, tick));

    std::vector<std::pair<int, NetSnapshot>> incoming;
    receive_snapshots(incoming);
    for (const auto& [slot, snapshot] : incoming)
    {
        if (slot < 0 || slot >= int(peers.size()))
            continue;
        Peer& peer = peers[size_t(slot)];
        if (peer.hasSnapshot && snapshot.tick <= peer.latest.tick)
            continue;
        peer.latest = snapshot;
        peer.hasSnapshot = true;
    }
    for (const Peer& peer : peers)
        if (peer.hasSnapshot)
            apply(engine, peer.entity, peer.latest);
}

void NetTestScene::draw_panel()
{
    if (!ImGui::Begin("net test"))
    {
        ImGui::End();
        return;
    }
    ImGui::Text("tick %u", tick);
    ImGui::Text("snapshot %d bytes", int(sizeof(NetSnapshot)));
    ImGui::Checkbox("loopback echo", &echo);
    ImGui::SliderInt("echo delay (ticks)", &echoDelayTicks, 0, 60);
    ImGui::SliderFloat("echo offset", &echoOffset, 0.0f, 40.0f);
    ImGui::Text("queued %d", int(echoQueue.size()));
    for (size_t i = 0; i < peers.size(); ++i)
        ImGui::Text("peer %d: %s, last tick %u", int(i), peers[i].hasSnapshot ? "live" : "waiting",
                    peers[i].latest.tick);
    ImGui::End();
}

void NetTestScene::on_update(GameCtrl& game, Engine& engine, float delta)
{
    GameState::on_update(game, engine, delta);
    auto& game_ = dynamic_cast<SplatGame&>(game);
    if (!loaded)
    {
        update_loading(game_, engine);
        return;
    }
    if (engine.input().key_press(SDL_SCANCODE_ESCAPE))
        engine.input().toggle_mouse_captured();

    free_cam(engine, delta);
    update_player(engine, game_, delta);
    animation::run_animators(engine.world(), engine.models(), delta);
    animation::run_material_anims(engine.world(), engine.models(), engine.renderer(), delta);
    apply_player_aim(engine, delta);
    apply_player_hair(engine, delta);
    animation::follow_poses(engine.world(), engine.models());
    update_player_weapons(engine, game_, delta);
    graphics::update_camera(engine);
}

void NetTestScene::on_fixed_update(GameCtrl& game, Engine& engine, float delta) {}

void NetTestScene::on_render(GameCtrl& game, Engine& engine, float delta)
{
    if (!loaded)
        return;
    auto& game_ = dynamic_cast<SplatGame&>(game);
    scene::update_world_transforms(engine.world(), engine.models(), engine.tick_alpha());
    capture_env_probes(engine);
    update_player_materials(engine, game_);

    auto& w = engine.world();
    const auto* t = localPlayer != ecs::null_entity ? w.try_get<scene::Transform>(localPlayer) : nullptr;
    const math::vec3 focus = t ? t->position : math::vec3{};
    update_scene_fx(engine, focus);
    update_sun_shadows(engine, focus);
    scene::render_models(w, engine.models(), engine.renderer());
    game_.particles->flush(w, frameDt);
    game_.paint->flush(w, engine.physics());
    draw_panel();
}
