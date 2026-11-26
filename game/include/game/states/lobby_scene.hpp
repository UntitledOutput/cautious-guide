#pragma once
#include "game/states/game_state.hpp"
#include "game/ui/layout.hpp"

#include <memory>
#include <random>

struct SplatGame;

class LobbyScene : public GameState
{
public:
    void on_enter(GameCtrl& game, Engine& engine) override;
    void on_exit(GameCtrl& game, Engine& engine) override;
    void on_update(GameCtrl& game, Engine& engine, float delta) override;
    void on_fixed_update(GameCtrl& game, Engine& engine, float delta) override;
    void on_render(GameCtrl& game, Engine& engine, float delta) override;

private:
    enum class Phase
    {
        Lobby,
        LeavingLobby,
        Matching,
        Starting,
        Leaving
    };

    void begin_matching(SplatGame& game);
    void join_next(SplatGame& game);

    std::unique_ptr<ui::LayoutInstance> background;
    std::unique_ptr<ui::LayoutInstance> lobby;
    std::unique_ptr<ui::LayoutInstance> matching;
    Phase phase = Phase::Lobby;
    float timer = 0.0f;
    float nextJoin = 0.0f;
    int joined = 0;
    std::mt19937 rng{7};
};
