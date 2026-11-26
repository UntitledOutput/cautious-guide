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

    class MatchResult
    {
    public:
        MatchResult(UiContext& ui, bool won, float ownShare, float otherShare, int points);

        void update(float seconds);
        void draw(graphics::RenderMgr& r) const;
        bool settled() const { return elapsed >= settle_seconds; }

    private:
        static constexpr float banner_seconds = 2.0f;
        static constexpr float meter_seconds = 2.5f;
        static constexpr float settle_seconds = 5.5f;

        std::unique_ptr<LayoutInstance> banner;
        std::unique_ptr<LayoutInstance> result;
        bool won = false;
        float ownShare = 0.0f;
        float otherShare = 0.0f;
        float elapsed = 0.0f;
        bool resultShown = false;
    };
}
