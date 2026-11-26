#include "game/session.hpp"

#include <algorithm>
#include <stdexcept>

namespace
{
    std::optional<std::string> lookup(const std::map<std::string, std::string>& config, const std::string& key)
    {
        const auto it = config.find(key);
        if (it == config.end() || it->second.empty())
            return std::nullopt;
        return it->second;
    }

    template <typename T, typename Parse>
    std::optional<T> parsed(const std::map<std::string, std::string>& config, const std::string& key, Parse parse)
    {
        const auto v = lookup(config, key);
        if (!v)
            return std::nullopt;
        try
        {
            return T(parse(*v));
        }
        catch (const std::exception&)
        {
            return std::nullopt;
        }
    }

    int to_int(const std::string& s) { return std::stoi(s); }
    float to_float(const std::string& s) { return std::stof(s); }
}

const std::vector<ModeInfo>& battle_modes()
{
    static const std::vector<ModeInfo> modes = {
        {BattleMode::Regular, "cRegular", "000", "100", "cPnt", "Vss_Regular_", 0.0f, 0},
        {BattleMode::Ranked, "cGachi", "002", "101", "cVar", "Vss_Gachi_", 1.0f, 10},
    };
    return modes;
}

const ModeInfo& mode_info(BattleMode mode)
{
    for (const ModeInfo& m : battle_modes())
        if (m.mode == mode)
            return m;
    return battle_modes().front();
}

bool mode_unlocked(const ModeInfo& mode, const PlayerProfile& profile) { return profile.level >= mode.requiredLevel; }

PlayerProfile profile_from_config(const std::map<std::string, std::string>& config, const std::string& prefix)
{
    PlayerProfile p;
    p.level = std::clamp(parsed<int>(config, prefix + "level", to_int).value_or(p.level), 1, max_level);
    p.levelProgress =
        std::clamp(parsed<float>(config, prefix + "level_progress", to_float).value_or(p.levelProgress), 0.0f, 1.0f);
    p.udemae = std::clamp(parsed<int>(config, prefix + "rank", to_int).value_or(p.udemae), -1, 10);
    p.udemaePoints = std::clamp(parsed<int>(config, prefix + "rank_points", to_int).value_or(p.udemaePoints), 0, 99);
    p.coins = std::clamp(parsed<int>(config, prefix + "coins", to_int).value_or(p.coins), 0, 9999999);
    p.shells = std::clamp(parsed<int>(config, prefix + "shells", to_int).value_or(p.shells), 0, 999);
    p.levelExpNext = std::max(1, parsed<int>(config, prefix + "level_exp_next", to_int).value_or(p.levelExpNext));
    return p;
}

ResultOverride result_override_from_config(const std::map<std::string, std::string>& config)
{
    ResultOverride o;
    if (const auto w = lookup(config, "result_win"))
    {
        if (*w == "1" || *w == "win")
            o.win = true;
        else if (*w == "0" || *w == "lose")
            o.win = false;
    }
    if (const auto own = parsed<float>(config, "result_own_percent", to_float))
        o.ownShare = std::clamp(*own / 100.0f, 0.0f, 1.0f);
    if (const auto other = parsed<float>(config, "result_other_percent", to_float))
        o.otherShare = std::clamp(*other / 100.0f, 0.0f, 1.0f);
    if (const auto pts = parsed<int>(config, "result_points", to_int))
        o.points = std::max(0, *pts);
    return o;
}

void MatchSession::reset(BattleMode mode_, std::string rule_, std::string map_)
{
    for (int i = 0; i < max_players; ++i)
        if (slots[size_t(i)])
            leave(i);
    mode = mode_;
    rule = std::move(rule_);
    map = std::move(map_);
    ++rev;
}

int MatchSession::join(RosterEntry entry)
{
    for (int i = 0; i < max_players; ++i)
    {
        if (slots[size_t(i)])
            continue;
        entry.team = i % 2;
        slots[size_t(i)] = std::move(entry);
        ++rev;
        if (onJoin)
            onJoin(i, *slots[size_t(i)]);
        return i;
    }
    return -1;
}

void MatchSession::leave(int slot)
{
    if (slot < 0 || slot >= max_players || !slots[size_t(slot)])
        return;
    slots[size_t(slot)].reset();
    ++rev;
    if (onLeave)
        onLeave(slot);
}

void MatchSession::set_ready(int slot, bool ready)
{
    if (slot < 0 || slot >= max_players || !slots[size_t(slot)])
        return;
    slots[size_t(slot)]->ready = ready;
    ++rev;
}

int MatchSession::count() const
{
    return int(std::count_if(slots.begin(), slots.end(), [](const auto& s) { return s.has_value(); }));
}

int MatchSession::local_slot() const
{
    for (int i = 0; i < max_players; ++i)
        if (slots[size_t(i)] && slots[size_t(i)]->local)
            return i;
    return -1;
}

std::vector<RosterEntry> MatchSession::roster() const
{
    std::vector<RosterEntry> out;
    for (const auto& s : slots)
        if (s)
            out.push_back(*s);
    return out;
}
