#pragma once
#include "ecs/entity.hpp"
#include "game/map/map.hpp"
#include "game/states/game_state.hpp"
#include "math/quaternion.hpp"
#include "math/vector.hpp"

#include <deque>
#include <future>
#include <memory>
#include <string>
#include <vector>

struct SplatGame;

struct NetSnapshot
{
    u32 tick = 0;
    math::vec3 position{};
    math::quat rotation = math::quat::identity();
    math::vec3 horizontalVelocity{};
    float verticalVelocity = 0.0f;
    bool swimming = false;
    bool shooting = false;
};

class NetTestScene : public GameState
{
public:
    void on_enter(GameCtrl& game, Engine& engine) override;
    void on_exit(GameCtrl& game, Engine& engine) override;
    void on_update(GameCtrl& game, Engine& engine, float delta) override;
    void on_fixed_update(GameCtrl& game, Engine& engine, float delta) override;
    void on_render(GameCtrl& game, Engine& engine, float delta) override;

private:
    struct Peer
    {
        ecs::Entity entity = ecs::null_entity;
        bool hasSnapshot = false;
        NetSnapshot latest;
    };

    void update_loading(SplatGame& game, Engine& engine);
    void spawn_players(SplatGame& game, Engine& engine);
    void net_tick(SplatGame& game, Engine& engine, float dt);
    void draw_panel();

    NetSnapshot capture(Engine& engine, ecs::Entity player, u32 tick) const;
    void apply(Engine& engine, ecs::Entity player, const NetSnapshot& snapshot) const;

    void send_snapshot(const NetSnapshot& snapshot);
    void receive_snapshots(std::vector<std::pair<int, NetSnapshot>>& out);

    std::future<MapPrefetch> loader;
    std::unique_ptr<MapBuild> build;
    StageResources stage;
    MapScene loadedMap;
    bool loaded = false;

    ecs::Entity cameraEntity = ecs::null_entity;
    ecs::Entity mapEntity = ecs::null_entity;
    ecs::Entity localPlayer = ecs::null_entity;
    std::vector<Peer> peers;

    u32 tick = 0;
    bool echo = true;
    int echoDelayTicks = 6;
    float echoOffset = 12.0f;
    std::deque<NetSnapshot> echoQueue;
};
