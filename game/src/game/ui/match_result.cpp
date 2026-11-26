#include "game/ui/match_result.hpp"

#include "game/ui/ui_context.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace ui
{
    namespace
    {
        constexpr const char* result_layout = "VS_Result_00";
        constexpr const char* meter_part = "L_Meter_00";

        std::u16string percent(float share)
        {
            const int tenths = int(std::lround(std::clamp(share, 0.0f, 1.0f) * 1000.0f));
            return to_u16(std::to_string(tenths / 10) + "." + std::to_string(tenths % 10));
        }
    }

    MatchResult::MatchResult(UiContext& ui, bool won_, float own, float other, int points)
        : won(won_)
        , ownShare(own)
        , otherShare(other)
    {
        banner = ui.make(won ? "Win_00" : "Lose_00");
        result = ui.make(result_layout);
        if (banner)
            banner->play("In");

        if (!result)
            return;
        result->set_frame("Type", won ? 0.0f : 1.0f);
        if (PaneState* winNode = result->pane("N_Win_00"))
            winNode->visible = won;
        if (PaneState* loseNode = result->pane("N_Lose_00"))
            loseNode->visible = !won;
        const std::u16string pointsText = ui.layout_text(result_layout, "T_NumUnit_00");
        result->set_text("T_NumUnit_00", pointsText.empty() ? to_u16(std::to_string(points))
                                                            : format_numbers(pointsText, {points}));
        if (LayoutInstance* meter = result->part(meter_part))
        {
            meter->set_text("T_PlayerPercent_00", percent(ownShare));
            meter->set_text("T_OppsitePercent_00", percent(otherShare));
            meter->set_frame("Meter", 0.0f);
        }
    }

    void MatchResult::update(float seconds)
    {
        elapsed += seconds;
        if (banner)
            banner->update(seconds);

        if (!resultShown && elapsed >= banner_seconds && result)
        {
            resultShown = true;
            result->play("In");
            result->play("WinLose");
            if (LayoutInstance* meter = result->part(meter_part))
                meter->play("Loop");
        }

        if (!result || !resultShown)
            return;
        result->update(seconds);
        if (LayoutInstance* meter = result->part(meter_part))
        {
            const float total = ownShare + otherShare;
            const float balance = total > 0.0f ? ownShare / total : 0.5f;
            const float t = std::clamp((elapsed - banner_seconds) / meter_seconds, 0.0f, 1.0f);
            const float eased = 1.0f - (1.0f - t) * (1.0f - t);
            meter->set_frame("Meter", eased * balance * meter->frame_count("Meter"));
        }
    }

    void MatchResult::draw(graphics::RenderMgr& r) const
    {
        if (resultShown && result)
            result->draw(r);
        else if (banner)
            banner->draw(r);
    }
}
