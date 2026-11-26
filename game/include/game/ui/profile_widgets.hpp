#pragma once
#include "game/session.hpp"
#include "game/ui/layout.hpp"

#include <string_view>

namespace ui
{
    class UiContext;

    void set_digits(LayoutInstance& numbers, long long value, int digits);
    void fill_player_status(UiContext& ui, LayoutInstance& owner, std::string_view ownerLayout,
                            const PlayerProfile& profile, bool showRank);
    void fill_matching_slot(UiContext& ui, LayoutInstance& slot, const RosterEntry& entry);
}
