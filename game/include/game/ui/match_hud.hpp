#pragma once
#include "game/ui/layout.hpp"

#include <memory>

namespace graphics
{
    class RenderMgr;
}

namespace ui
{
    class UiContext;

    struct HudInput
    {
        float special = 0.0f;
        float secondsLeft = 0.0f;
    };

    class MatchHud
    {
    public:
        explicit MatchHud(UiContext& ui);

        void show();
        void hide();
        void start_countdown();
        bool countdown_finished() const { return phase == Phase::Done; }
        bool go_started() const { return phase == Phase::Go || phase == Phase::Done; }
        void start_finish();
        bool finish_done() const { return finishState == Finish::Done; }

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

        enum class Finish
        {
            None,
            Counting,
            In,
            Hold,
            Out,
            Done
        };

        void update_countdown(float seconds);
        void update_special(const HudInput& input);
        void update_timer(const HudInput& input);
        void update_finish(float seconds);

        std::unique_ptr<LayoutInstance> mainLayout;
        std::unique_ptr<LayoutInstance> readyGo;
        std::unique_ptr<LayoutInstance> finish;

        Phase phase = Phase::Idle;
        float phaseTime = 0.0f;
        bool specialFull = false;
        bool visible = false;
        int lastSecond = -1;
        int lastCountdown = 0;
        Finish finishState = Finish::None;
        float finishTime = 0.0f;
    };
}
