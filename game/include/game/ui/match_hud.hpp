#pragma once
#include "game/ui/layout.hpp"

#include <memory>

class Engine;

namespace graphics
{
    class RenderMgr;
}

namespace ui
{
    struct HudInput
    {
        float special = 0.0f;
    };

    class MatchHud
    {
    public:
        explicit MatchHud(Engine& engine);

        void start_countdown();
        bool countdown_finished() const { return phase == Phase::Done; }
        void update(float seconds, const HudInput& input);
        void draw(graphics::RenderMgr& r) const;

        LayoutInstance* main() { return mainLayout.get(); }

    private:
        enum class Phase
        {
            Idle,
            ReadyIn,
            ReadyHold,
            ReadyOut,
            Go,
            Done
        };

        void update_countdown(float seconds);
        void update_special(const HudInput& input);

        LayoutLibrary layouts;
        MessageLibrary messages;
        std::unique_ptr<LayoutInstance> mainLayout;
        std::unique_ptr<LayoutInstance> readyGo;

        Phase phase = Phase::Idle;
        float phaseTime = 0.0f;
        bool specialFull = false;
    };
}