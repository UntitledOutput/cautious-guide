#pragma once
#include "core/engine.hpp"
#include "ecs/command_buffer.hpp"
#include "fx/paint.hpp"
#include "fx/particle.hpp"
#include "game/collision_layers.hpp"
#include "game/session.hpp"
#include "game/splat_points.hpp"
#include "game/states/game_state.hpp"
#include "game/ui/screen_overlay.hpp"
#include "game/ui/ui_context.hpp"
#include "graphics/model.hpp"

#include <cstddef>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <vector>


inline std::string stage_label(std::string_view map)
{
    std::string out(map);
    if (out.starts_with("Fld_"))
        out.erase(0, 4);
    if (const size_t cut = out.find('_'); cut != std::string::npos)
        out.resize(cut);
    return out;
}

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

    std::unique_ptr<ui::UiContext> ui;
    std::unique_ptr<ui::ScreenOverlay> overlay;
    std::vector<RosterEntry> roster;
    MatchSession session;
    PlayerProfile profile;
    ResultOverride resultOverride;
    SplatPointTracker splatPoints;

    std::string config_or(const std::string& key, const std::string& fallback) const
    {
        const auto it = config.find(key);
        return it != config.end() && !it->second.empty() ? it->second : fallback;
    }

private:
    std::mt19937 inkRng{1};
    ecs::CommandBuffer commandBuffer;

    std::unique_ptr<GameState> currentGameState;
    std::unique_ptr<GameState> cachedGameState;
};
