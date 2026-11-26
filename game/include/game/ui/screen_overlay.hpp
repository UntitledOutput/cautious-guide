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

    class ScreenOverlay
    {
    public:
        explicit ScreenOverlay(UiContext& ui);

        void cover(bool withLoading = true, float minimumLoadingSeconds = 0.0f);
        void cover_now(bool withLoading = false);
        void reveal();

        bool covered() const { return state == State::Covered && loadingReady(); }
        bool clear() const { return state == State::Clear; }

        void update(float seconds);
        void draw(graphics::RenderMgr& r) const;

    private:
        enum class State
        {
            Clear,
            Covering,
            Covered,
            Revealing
        };

        bool loadingReady() const;
        void show_loading();
        void hide_loading();

        std::unique_ptr<LayoutInstance> fade;
        std::unique_ptr<LayoutInstance> loading;
        LayoutInstance* icon = nullptr;
        State state = State::Clear;
        bool loadingShown = false;
        bool loadingLeaving = false;
        int coveredFrames = 0;
        float loadingTime = 0.0f;
        float loadingMinimum = 0.0f;
    };
}
