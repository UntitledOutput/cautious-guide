#include "game/states/game_state.hpp"

#include "core/engine.hpp"

void GameState::on_enter(GameCtrl& game, Engine& engine) { engine.regen_world(); }

void GameState::on_update(GameCtrl& game, Engine& engine, float delta) { frameDt = delta; }
