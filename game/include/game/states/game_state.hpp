#pragma once
#include "core/types.hpp"

class Engine;
class GameCtrl;

class GameState
{
public:
    GameState() {}

    virtual ~GameState() = default;
    GameState(const GameState&) = delete;
    GameState& operator=(const GameState&) = delete;

    virtual void on_enter(GameCtrl& game, Engine& engine);
    virtual void on_exit(GameCtrl& game, Engine& engine) = 0;
    virtual void on_update(GameCtrl& game, Engine& engine, float delta);
    virtual void on_fixed_update(GameCtrl& game, Engine& engine, float delta) = 0;
    virtual void on_render(GameCtrl& game, Engine& engine, float delta) = 0;

protected:
    float frameDt;
};
