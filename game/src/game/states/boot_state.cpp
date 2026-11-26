#include "game/states/boot_state.hpp"

#include "core/engine.hpp"
#include "game/game.hpp"
#include "game/states/lobby_scene.hpp"
#include "game/states/match_scene.hpp"

#include <memory>

void BootState::on_enter(GameCtrl& game, Engine& engine)
{
    GameState::on_enter(game, engine);

    auto splatGame = dynamic_cast<SplatGame*>(&game);
    if (splatGame->config_or("start", "lobby") == "match")
        splatGame->load_new_state(std::make_unique<MatchScene>());
    else
        splatGame->load_new_state(std::make_unique<LobbyScene>());
}

void BootState::on_exit(GameCtrl& game, Engine& engine) {}

void BootState::on_update(GameCtrl& game, Engine& engine, float delta) {}

void BootState::on_fixed_update(GameCtrl& game, Engine& engine, float delta) {}

void BootState::on_render(GameCtrl& game, Engine& engine, float delta) {}
