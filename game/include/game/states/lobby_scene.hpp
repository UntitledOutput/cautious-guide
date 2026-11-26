#pragma once
#include "game/session.hpp"
#include "game/states/game_state.hpp"
#include "game/ui/layout.hpp"

#include <array>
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

    void setup_mode_buttons(SplatGame& game);
    void select_mode(SplatGame& game, int index);
    void update_lobby_input(SplatGame& game, Engine& engine);
    void begin_matching(SplatGame& game);
    void fill_local_players(SplatGame& game);
    void sync_slots(SplatGame& game);
    void refresh_texts(SplatGame& game);

    std::unique_ptr<ui::LayoutInstance> background;
    std::unique_ptr<ui::LayoutInstance> lobby;
    std::unique_ptr<ui::LayoutInstance> matching;
    Phase phase = Phase::Lobby;
    float timer = 0.0f;
    float nextJoin = 0.0f;
    int selected = 0;
    int fillTarget = MatchSession::max_players;
    u32 shownRevision = 0xFFFFFFFFu;
    std::array<bool, MatchSession::max_players> slotShown{};
    std::mt19937 rng{7};
    float listOffset = 0.0f;
};
