#pragma once
#include "core/types.hpp"

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

struct PlayerProfile
{
    int level = 1;
    float levelProgress = 0.0f;
    int udemae = -1;
    int udemaePoints = 0;
    int coins = 0;
    int shells = 0;
    int levelExpNext = 1000;
};

struct RosterEntry
{
    std::string name;
    int team = 0;
    bool local = false;
    bool ready = false;
    PlayerProfile profile;
};

enum class BattleMode
{
    Regular,
    Ranked
};

struct ModeInfo
{
    BattleMode mode = BattleMode::Regular;
    std::string nameLabel;
    std::string explainLabel;
    std::string lockedLabel;
    std::string defaultRule;
    std::string colorSetPrefix;
    float buttonFrame = 0.0f;
    int requiredLevel = 0;
};

const std::vector<ModeInfo>& battle_modes();
const ModeInfo& mode_info(BattleMode mode);
bool mode_unlocked(const ModeInfo& mode, const PlayerProfile& profile);

struct ResultOverride
{
    std::optional<bool> win;
    std::optional<float> ownShare;
    std::optional<float> otherShare;
    std::optional<int> points;
};

constexpr int max_level = 50;

PlayerProfile profile_from_config(const std::map<std::string, std::string>& config, const std::string& prefix);
ResultOverride result_override_from_config(const std::map<std::string, std::string>& config);

class MatchSession
{
public:
    static constexpr int max_players = 8;

    void reset(BattleMode mode, std::string rule, std::string map);
    int join(RosterEntry entry);
    void leave(int slot);
    void set_ready(int slot, bool ready);

    const std::optional<RosterEntry>& slot(int index) const { return slots[size_t(index)]; }
    int count() const;
    bool full() const { return count() >= max_players; }
    int local_slot() const;
    std::vector<RosterEntry> roster() const;
    u32 revision() const { return rev; }

    BattleMode mode = BattleMode::Regular;
    std::string rule = "cPnt";
    std::string map;

    std::function<void(int slot, const RosterEntry& entry)> onJoin;
    std::function<void(int slot)> onLeave;

private:
    std::array<std::optional<RosterEntry>, max_players> slots;
    u32 rev = 0;
};
