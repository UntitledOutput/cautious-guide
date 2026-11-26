#include "game/ui/screen_overlay.hpp"

#include "game/ui/ui_context.hpp"

namespace ui
{
    namespace
    {
        constexpr const char* fade_layout = "Cmn_FadeWipe_00";
        constexpr const char* loading_layout = "Cmn_Loading_00";
        constexpr const char* cover_anim = "In_00";
        constexpr const char* reveal_anim = "Out_00";
    }

    ScreenOverlay::ScreenOverlay(UiContext& ui)
    {
        fade = ui.make(fade_layout);
        loading = ui.make(loading_layout);
        icon = loading ? loading->part("L_Loading_00") : nullptr;
    }

    void ScreenOverlay::cover(bool withLoading, float minimumLoadingSeconds)
    {
        loadingMinimum = minimumLoadingSeconds;
        if (state == State::Covered || state == State::Covering)
        {
            if (withLoading)
                show_loading();
            return;
        }
        state = State::Covering;
        coveredFrames = 0;
        if (fade)
            fade->play(cover_anim);
        if (withLoading)
            show_loading();
    }

    void ScreenOverlay::cover_now(bool withLoading)
    {
        state = State::Covered;
        coveredFrames = 2;
        if (fade)
        {
            fade->play(cover_anim);
            fade->set_frame(cover_anim, fade->frame_count(cover_anim));
            fade->stop(cover_anim);
        }
        if (withLoading)
            show_loading();
    }

    void ScreenOverlay::reveal()
    {
        if (state == State::Clear || state == State::Revealing)
            return;
        state = State::Revealing;
        if (fade)
            fade->play(reveal_anim);
        hide_loading();
    }

    void ScreenOverlay::show_loading()
    {
        if (loadingShown && !loadingLeaving)
            return;
        loadingShown = true;
        loadingLeaving = false;
        loadingTime = 0.0f;
        if (icon)
            icon->play("In");
    }

    void ScreenOverlay::hide_loading()
    {
        if (!loadingShown || loadingLeaving)
            return;
        loadingLeaving = true;
        if (icon)
        {
            icon->stop("Loop");
            icon->play("Out");
        }
    }

    bool ScreenOverlay::loadingReady() const
    {
        if (!loadingShown || !icon)
            return coveredFrames >= 2;
        return coveredFrames >= 2 && !icon->is_playing("In") && loadingTime >= loadingMinimum;
    }

    void ScreenOverlay::update(float seconds)
    {
        if (fade && state != State::Clear)
            fade->update(seconds);
        if (loading && loadingShown)
        {
            loading->update(seconds);
            if (!loadingLeaving)
                loadingTime += seconds;
        }

        if (icon && loadingShown && !loadingLeaving && !icon->is_playing("In") && !icon->is_playing("Loop"))
            icon->play("Loop");
        if (icon && loadingLeaving && !icon->is_playing("Out"))
        {
            loadingShown = false;
            loadingLeaving = false;
        }

        switch (state)
        {
            case State::Covering:
                if (!fade || !fade->is_playing(cover_anim))
                    state = State::Covered;
                break;
            case State::Covered:
                ++coveredFrames;
                break;
            case State::Revealing:
                if (!fade || !fade->is_playing(reveal_anim))
                    state = State::Clear;
                break;
            default:
                break;
        }
    }

    void ScreenOverlay::draw(graphics::RenderMgr& r) const
    {
        if (fade && state != State::Clear)
            fade->draw(r);
        if (loading && loadingShown)
            loading->draw(r);
    }
}
