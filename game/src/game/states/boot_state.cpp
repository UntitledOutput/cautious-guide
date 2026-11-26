#include "game/states/boot_state.hpp"

#include "core/engine.hpp"
#include "game/game.hpp"
#include "game/states/lobby_scene.hpp"
#include "game/states/match_scene.hpp"
#include "game/states/net_test_scene.hpp"

#include <memory>
#include <string>

void BootState::on_enter(GameCtrl& game, Engine& engine)
{
    GameState::on_enter(game, engine);

    auto splatGame = dynamic_cast<SplatGame*>(&game);
    splatGame->profile = profile_from_config(splatGame->config, "");
    splatGame->resultOverride = result_override_from_config(splatGame->config);
    const BattleMode mode =
        splatGame->config_or("mode", "regular") == "ranked" ? BattleMode::Ranked : BattleMode::Regular;
    const ModeInfo& info = mode_info(mode);
    splatGame->session.reset(mode, splatGame->config_or(mode == BattleMode::Ranked ? "ranked_rule" : "regular_rule",
                                                        info.defaultRule),
                             splatGame->config_or("map", ""));
    const std::string start = splatGame->config_or("start", "lobby");
    if (start == "nettest")
        splatGame->load_new_state(std::make_unique<NetTestScene>());
    else if (start == "match")
        splatGame->load_new_state(std::make_unique<MatchScene>());
    else
        splatGame->load_new_state(std::make_unique<LobbyScene>());
}

void BootState::on_exit(GameCtrl& game, Engine& engine) {}

void BootState::on_update(GameCtrl& game, Engine& engine, float delta) {}

void BootState::on_fixed_update(GameCtrl& game, Engine& engine, float delta) {}

void BootState::on_render(GameCtrl& game, Engine& engine, float delta) {}
