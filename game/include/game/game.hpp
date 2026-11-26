#pragma once
#include "core/engine.hpp"
#include "ecs/command_buffer.hpp"
#include "fx/paint.hpp"
#include "fx/particle.hpp"
#include "game/collision_layers.hpp"
#include "game/shader_watcher.hpp"
#include "game/states/game_state.hpp"
#include "graphics/model.hpp"

#include <cstddef>
#include <memory>
#include <random>

struct SplatGame : GameCtrl
{
    void on_init(Engine&) override;
    void on_render(Engine&, double alpha) override;

    void on_update(Engine&, double delta) override;
    void on_fixed_update(Engine&, double delta) override;

    void load_new_state(std::unique_ptr<GameState> state);

    void seed_ink(u32 seed) { inkRng.seed(seed); }

    size_t next_stamp(size_t count) { return count ? size_t(inkRng() % count) : 0; }

    std::unique_ptr<fx::PaintMgr> paint;
    std::unique_ptr<fx::ParticleMgr> particles;

    std::map<std::string, std::string> config;

private:
    std::mt19937 inkRng{1};
    ecs::CommandBuffer commandBuffer;
    ShaderWatcher shaderWatcher;

    std::unique_ptr<GameState> currentGameState;
    std::unique_ptr<GameState> cachedGameState;
};
