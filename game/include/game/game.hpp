#pragma once
#include "engine.hpp"
#include "core/commands.hpp"
#include "fx/paint.hpp"
#include "graphics/model.hpp"
#include "states/state_base.hpp"
#include "fx/particle.hpp"

struct SplatGame : GameCtrl
{
	void on_init(Engine&) override;
	void on_render(Engine&, double alpha) override;
    
    void on_update(Engine&, double delta) override;
    void on_fixed_update(Engine&, double delta) override;

    void load_new_state(std::unique_ptr<GameState> state);

    std::unique_ptr<fx::PaintMgr> paint;
    std::unique_ptr<fx::ParticleMgr> particles;


private:
    ecs::CommandBuffer commandBuffer;

    std::unique_ptr<GameState> currentGameState;
    std::unique_ptr<GameState> cachedGameState;

};
constexpr u32 L_Ground = 1 << 0, L_Player = 1 << 1, L_Paint = 1 << 2, L_Grate = 1 << 3;
