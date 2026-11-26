#include "game/ui/match_hud.hpp"

#include "game/ui/ui_context.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace ui
{
    namespace
    {
        constexpr float ready_hold_seconds = 1.0f;
        constexpr float finish_hold_seconds = 1.5f;
        constexpr int countdown_from = 10;
        constexpr const char* main_layout = "VS_MainTV_00";
        constexpr const char* countdown_layout = "Cmn_ReadyGo_00";
        constexpr const char* finish_layout = "Cmn_CountDownFinish_00";
        constexpr const char* gauge_part = "L_SuperGauge_00";
        constexpr const char* timer_part = "L_Timer_00";
        constexpr const char* ready_part = "L_Ready_00";
    }

    MatchHud::MatchHud(UiContext& ui)
    {
        mainLayout = ui.make(main_layout);
        readyGo = ui.make(countdown_layout);
        finish = ui.make(finish_layout);

        if (LayoutInstance* ready = readyGo ? readyGo->part(ready_part) : nullptr)
            if (PaneState* source = ready->pane("T_Text_00"))
            {
                for (const char* target : {"T_Char_00", "T_Char_01", "T_Char_02"})
                    ready->set_text(target, source->text);
                source->visible = false;
            }

        if (mainLayout)
            if (LayoutInstance* gauge = mainLayout->part(gauge_part))
                gauge->set_frame("Gauge", 0.0f);

        TeamPalette rival = team_palette();
        if (mainLayout && rival.valid)
        {
            std::swap(rival.mine, rival.rival);
            for (int i = 0; i < 4; ++i)
                if (LayoutInstance* icon = mainLayout->part("L_Opposite_0" + std::to_string(i)))
                    icon->set_palette(rival);
        }
    }

    void MatchHud::show()
    {
        if (visible || !mainLayout)
            return;
        visible = true;
        mainLayout->play("In");
        if (LayoutInstance* gauge = mainLayout->part(gauge_part))
        {
            gauge->play("LoopGauge");
            gauge->set_frame("Gauge", 0.0f);
        }
        if (LayoutInstance* timer = mainLayout->part(timer_part))
        {
            timer->play("Valid");
            timer->play("In");
            timer->play("Loop");
        }
    }

    void MatchHud::hide()
    {
        if (!visible || !mainLayout)
            return;
        mainLayout->play("Out");
        if (LayoutInstance* timer = mainLayout->part(timer_part))
            timer->play("Out");
    }

    void MatchHud::start_countdown()
    {
        if (!readyGo)
        {
            phase = Phase::Done;
            return;
        }
        readyGo->play("InReady");
        if (LayoutInstance* ready = readyGo->part(ready_part))
            ready->play("In");
        phase = Phase::ReadyIn;
        phaseTime = 0.0f;
    }

    void MatchHud::start_finish()
    {
        if (finishState == Finish::In || finishState == Finish::Hold || finishState == Finish::Out ||
            finishState == Finish::Done)
            return;
        finishTime = 0.0f;
        if (!finish || !finish->play("InText"))
        {
            finishState = Finish::Done;
            return;
        }
        finishState = Finish::In;
        hide();
    }

    void MatchHud::update(float seconds, const HudInput& input)
    {
        update_countdown(seconds);
        update_special(input);
        update_timer(input);
        update_finish(seconds);
        if (mainLayout)
            mainLayout->update(seconds);
        if (readyGo && phase != Phase::Idle && phase != Phase::Done)
            readyGo->update(seconds);
        if (finish && finishState != Finish::None && finishState != Finish::Done)
            finish->update(seconds);
    }

    void MatchHud::update_countdown(float seconds)
    {
        if (!readyGo)
            return;
        phaseTime += seconds;
        LayoutInstance* ready = readyGo->part(ready_part);

        switch (phase)
        {
            case Phase::ReadyIn:
                if (!readyGo->is_playing("InReady") && !(ready && ready->is_playing("In")))
                {
                    phase = Phase::ReadyHold;
                    phaseTime = 0.0f;
                }
                break;
            case Phase::ReadyHold:
                if (phaseTime >= ready_hold_seconds)
                {
                    readyGo->play("OutReady");
                    if (ready)
                        ready->play("Out");
                    phase = Phase::ReadyOut;
                    phaseTime = 0.0f;
                }
                break;
            case Phase::ReadyOut:
                if (!readyGo->is_playing("OutReady"))
                {
                    readyGo->play("Go");
                    phase = Phase::Go;
                    phaseTime = 0.0f;
                }
                break;
            case Phase::Go:
                if (!readyGo->is_playing("Go"))
                    phase = Phase::Done;
                break;
            default:
                break;
        }
    }

    void MatchHud::update_timer(const HudInput& input)
    {
        if (!mainLayout)
            return;
        const int whole = std::max(0, int(std::ceil(input.secondsLeft)));
        if (whole != lastSecond)
        {
            lastSecond = whole;
            const std::string seconds = std::to_string(whole % 60);
            const std::string text = std::to_string(whole / 60) + ":" + (seconds.size() < 2 ? "0" : "") + seconds;
            if (LayoutInstance* timer = mainLayout->part(timer_part))
                timer->set_text("T_Time_00", to_u16(text));
        }

        if (!finish || finishState == Finish::In || finishState == Finish::Hold || finishState == Finish::Out ||
            finishState == Finish::Done || !visible)
            return;
        if (whole >= 1 && whole <= countdown_from && whole != lastCountdown && input.secondsLeft > 0.0f)
        {
            lastCountdown = whole;
            finish->play("Number" + std::to_string(whole));
            finishState = Finish::Counting;
        }
    }

    void MatchHud::update_finish(float seconds)
    {
        if (!finish)
            return;
        finishTime += seconds;
        switch (finishState)
        {
            case Finish::In:
                if (!finish->is_playing("InText"))
                {
                    finishState = Finish::Hold;
                    finishTime = 0.0f;
                }
                break;
            case Finish::Hold:
                if (finishTime >= finish_hold_seconds)
                {
                    finish->play("OutText");
                    finishState = Finish::Out;
                }
                break;
            case Finish::Out:
                if (!finish->is_playing("OutText"))
                    finishState = Finish::Done;
                break;
            default:
                break;
        }
    }

    void MatchHud::update_special(const HudInput& input)
    {
        LayoutInstance* gauge = mainLayout ? mainLayout->part(gauge_part) : nullptr;
        if (!gauge)
            return;

        const float charge = std::clamp(input.special, 0.0f, 1.0f);
        const bool full = charge >= 1.0f;
        if (!full)
            gauge->set_frame("Gauge", charge * gauge->frame_count("Gauge"));

        if (full && !specialFull)
        {
            gauge->set_frame("Gauge", gauge->frame_count("Gauge"));
            gauge->play("Max");
            gauge->play("LoopMax");
            gauge->play("Loop");
            gauge->play("InText");
        }
        else if (!full && specialFull)
        {
            gauge->stop("LoopMax");
            gauge->stop("Loop");
            gauge->play("OutText");
        }
        specialFull = full;
    }

    void MatchHud::draw(graphics::RenderMgr& r) const
    {
        if (mainLayout && visible)
            mainLayout->draw(r);
        if (readyGo && phase != Phase::Idle && phase != Phase::Done)
            readyGo->draw(r);
        if (finish && finishState != Finish::None && finishState != Finish::Done)
            finish->draw(r);
    }
}
