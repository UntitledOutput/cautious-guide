#include "game/ui/match_hud.hpp"

#include <algorithm>

namespace ui
{
    namespace
    {
        constexpr float ready_hold_seconds = 1.0f;
        constexpr const char* main_layout = "Shr_MainTV_00";
        constexpr const char* countdown_layout = "Cmn_ReadyGo_00";
        constexpr const char* gauge_part = "L_SuperGauge_00";
        constexpr const char* ready_part = "L_Ready_00";

        std::unique_ptr<LayoutInstance> instantiate(LayoutLibrary& lib, const MessageLibrary& msg, const char* name)
        {
            const LayoutResource* res = lib.get(name);
            if (!res)
                return nullptr;
            auto out = std::make_unique<LayoutInstance>(*res);
            out->apply_messages(msg);
            return out;
        }
    }

    MatchHud::MatchHud(Engine& engine) : layouts(engine), messages(engine)
    {
        mainLayout = instantiate(layouts, messages, main_layout);
        readyGo = instantiate(layouts, messages, countdown_layout);

        if (LayoutInstance* ready = readyGo ? readyGo->part(ready_part) : nullptr)
            if (PaneState* source = ready->pane("T_Text_00"))
            {
                for (const char* target : {"T_Char_00", "T_Char_01", "T_Char_02"})
                    ready->set_text(target, source->text);
                source->visible = false;
            }

        if (mainLayout)
        {
            mainLayout->play("In");
            if (LayoutInstance* gauge = mainLayout->part(gauge_part))
            {
                gauge->play("LoopGauge");
                gauge->set_frame("Gauge", 0.0f);
            }
        }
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

    void MatchHud::update(float seconds, const HudInput& input)
    {
        update_countdown(seconds);
        update_special(input);
        if (mainLayout)
            mainLayout->update(seconds);
        if (readyGo && phase != Phase::Idle && phase != Phase::Done)
            readyGo->update(seconds);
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
        if (mainLayout)
            mainLayout->draw(r);
        if (readyGo && phase != Phase::Idle && phase != Phase::Done)
            readyGo->draw(r);
    }
}