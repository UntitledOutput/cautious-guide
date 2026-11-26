#include "game/ui/profile_widgets.hpp"

#include "game/ui/ui_context.hpp"

#include <algorithm>
#include <cstdio>
#include <string>

namespace ui
{
    namespace
    {
        std::u16string formatted(UiContext& ui, std::string_view layout, std::string_view label,
                                 std::initializer_list<long long> values)
        {
            const std::u16string message = ui.layout_text(layout, label);
            if (message.empty())
                return to_u16(std::to_string(*values.begin()));
            return format_numbers(message, values);
        }
    }

    void set_digits(LayoutInstance& numbers, long long value, int digits)
    {
        value = std::max(0LL, value);
        for (int i = 0; i < digits; ++i)
        {
            LayoutInstance* digit = numbers.part("L_Number_0" + std::to_string(i));
            if (!digit)
                continue;
            const int d = int(value % 10);
            value /= 10;
            digit->set_frame("Number", float(d * 5));
        }
    }

    void fill_player_status(UiContext& ui, LayoutInstance& owner, std::string_view ownerLayout,
                            const PlayerProfile& profile, bool showRank)
    {
        LayoutInstance* status = owner.part("L_PlayerStatus_00");
        if (!status)
            return;
        const bool rankVisible = showRank && profile.udemae >= 0;
        status->set_frame("Type", rankVisible ? 1.0f : 0.0f);

        if (LayoutInstance* rank = status->part("L_Rank_00"))
        {
            const std::string prefix = "L_PlayerStatus_00-L_Rank_00-";
            const bool capped = profile.level >= max_level;
            const float progress = capped ? 1.0f : std::clamp(profile.levelProgress, 0.0f, 1.0f);
            const long long next = std::max(1, profile.levelExpNext);
            const long long have = capped ? next : (long long)(progress * float(next));
            rank->set_text("T_Rank_00", formatted(ui, ownerLayout, prefix + "T_Rank_00", {profile.level}));
            rank->set_text("T_RankNum_00", formatted(ui, ownerLayout, prefix + "T_RankNum_00", {have, next}));
            rank->set_frame("Cap", capped ? 1.0f : 0.0f);
            rank->set_frame("OffMeter", 0.0f);
            rank->set_frame("Meter", progress * rank->frame_count("Meter"));
        }

        if (LayoutInstance* udemae = status->part("L_Udemae_00"))
        {
            if (rankVisible)
            {
                char label[16];
                std::snprintf(label, sizeof label, "Udemae_%02d", std::clamp(profile.udemae, 0, 10));
                udemae->set_text("T_Udemae_00", ui.common("Udemae", label));
                udemae->set_text("T_UdemaNum_00",
                                 formatted(ui, ownerLayout, "L_PlayerStatus_00-L_Udemae_00-T_UdemaNum_00",
                                           {profile.udemaePoints}));
                udemae->set_frame("OffUdemaeNum", 0.0f);
                udemae->set_frame("Open", udemae->frame_count("Open"));
            }
        }

        if (LayoutInstance* coins = status->part("L_Numbers_00"))
            set_digits(*coins, profile.coins, 7);
        if (LayoutInstance* shells = status->part("L_Numbers_01"))
            set_digits(*shells, profile.shells, 3);
    }

    void fill_matching_slot(UiContext& ui, LayoutInstance& slot, const RosterEntry& entry)
    {
        slot.set_text("T_MiiName_00", to_u16(entry.name));
        slot.set_text("T_RankNum_00", formatted(ui, "Mth_Matching_00", "L_MiiName_00-T_RankNum_00",
                                                {entry.profile.level}));
    }
}
