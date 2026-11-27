#include "game/states/lobby_scene.hpp"

#include "core/engine.hpp"
#include "game/game.hpp"
#include "game/states/match_scene.hpp"
#include "game/ui/profile_widgets.hpp"
#include "game/ui/ui_context.hpp"
#include "graphics/camera.hpp"
#include "scene/transform.hpp"

#include <SDL.h>

#include <algorithm>
#include <string>

namespace
{
    constexpr int button_count = 5;
    constexpr float start_hold_seconds = 2.5f;
    constexpr float join_min_seconds = 0.35f;
    constexpr float join_max_seconds = 1.1f;
    constexpr const char* lobby_layout = "Lby_MainTV_00";
    constexpr const char* matching_layout = "Mth_Matching_00";

    bool confirm_pressed(Engine& engine)
    {
        auto& act = engine.actions();

        return act.pressed(act.find("ui_press"));
    }

    int vertical_input(Engine& engine)
    {
        auto& act = engine.actions();

        auto move = act.axis2(act.find("move"));
        if (move.y > 0)
            return -1;
        if (move.y < 0)
            return 1;
        return 0;
    }

    std::string button_name(int i) { return "L_ModeButton_0" + std::to_string(i); }
    std::string slot_name(int i) { return "L_MiiName_0" + std::to_string(i); }

    void set_match_texts(ui::LayoutInstance& layout, const std::u16string& stage, const std::u16string& rule)
    {
        for (const char* p : {"T_Stage_00", "T_Stage_01", "T_Stage_02"})
            layout.set_text(p, stage);
        layout.set_text("T_Rule_00", rule);
    }

    float pane_center_y(const ui::LayoutInstance& layout, const ui::PaneState& state, std::string_view name)
    {
        const int index = layout.resource().layout.find_pane(name);
        if (index < 0)
            return state.translate.y;
        const int origin = layout.resource().layout.panes[size_t(index)].origin_y();
        const float h = state.size.y * state.scale.y;
        const float top = origin == 1 ? 0.0f : origin == 2 ? h : h * 0.5f;
        return state.translate.y + top - h * 0.5f;
    }

    void scroll_mode_list(ui::LayoutInstance& lobby, int selected, float& offset, float blend)
    {
        const auto& layout = lobby.resource().layout;
        const int listIndex = layout.find_pane("N_ModeBtn_00");
        ui::PaneState* list = lobby.pane("N_ModeBtn_00");
        ui::PaneState* button = lobby.pane(button_name(selected));
        if (listIndex < 0 || !list || !button)
            return;
        const float rest = layout.panes[size_t(listIndex)].translate.y;
        const float target = rest - button->translate.y;
        offset += (target - offset) * std::clamp(blend, 0.0f, 1.0f);
        list->translate.y = offset;
    }
}

void LobbyScene::on_enter(GameCtrl& game, Engine& engine)
{
    GameState::on_enter(game, engine);
    engine.input().set_mouse_captured(false);

    auto& game_ = dynamic_cast<SplatGame&>(game);
    game_.roster.clear();
    ui::set_team_palette({});

    auto cam = engine.world().create();
    engine.world().add<graphics::Camera>(cam);
    engine.world().add<scene::Transform>(cam);

    const auto& modes = battle_modes();
    selected = 0;
    for (size_t i = 0; i < modes.size(); ++i)
        if (modes[i].mode == game_.session.mode && mode_unlocked(modes[i], game_.profile))
            selected = int(i);

    background = game_.ui->make("Cmn_BG_00");
    if (background)
    {
        background->play("In");
        background->play("Loop");
    }
    lobby = game_.ui->make(lobby_layout);
    if (lobby)
    {
        lobby->set_frame("VSGameMode", 1.0f);
        if (ui::PaneState* flags = lobby->pane("L_FlagMeter_00"))
            flags->visible = false;
        setup_mode_buttons(game_);
        ui::fill_player_status(*game_.ui, *lobby, lobby_layout, game_.profile, false);
        lobby->play("In");
        lobby->play("InMain");
    }
    matching = game_.ui->make(matching_layout);
    if (matching)
    {
        for (int i = 0; i < MatchSession::max_players; ++i)
            if (ui::PaneState* slot = matching->pane(slot_name(i)))
                slot->visible = false;
    }
    select_mode(game_, selected);
    listOffset = 0.0f;
    if (lobby)
    {
        const int listIndex = lobby->resource().layout.find_pane("N_ModeBtn_00");
        listOffset = listIndex >= 0 ? lobby->resource().layout.panes[size_t(listIndex)].translate.y : 0.0f;
        scroll_mode_list(*lobby, selected, listOffset, 1.0f);
    }

    phase = Phase::Lobby;
    timer = 0.0f;
    slotShown.fill(false);
    shownRevision = 0xFFFFFFFFu;
    rng.seed(u32(std::stoul(game_.config_or("lobby_seed", "7"))));
    game_.overlay->reveal();
}

void LobbyScene::on_exit(GameCtrl& game, Engine& engine)
{
    background.reset();
    lobby.reset();
    matching.reset();
}

void LobbyScene::setup_mode_buttons(SplatGame& game)
{
    const auto& modes = battle_modes();
    for (int i = 0; i < button_count; ++i)
    {
        ui::LayoutInstance* button = lobby->part(button_name(i));
        if (!button)
            continue;
        if (i >= int(modes.size()))
        {
            if (ui::PaneState* pane = lobby->pane(button_name(i)))
                pane->visible = false;
            continue;
        }
        const ModeInfo& mode = modes[size_t(i)];
        const bool unlocked = mode_unlocked(mode, game.profile);
        if (ui::PaneState* friendBadge = button->pane("N_Friend_00"))
            friendBadge->visible = false;
        button->set_frame("VSGameMode", mode.buttonFrame);
        const std::u16string name = game.ui->common("VSGameModeName", mode.nameLabel);
        button->set_text("T_ModeName_00", name);
        button->set_text("T_ModeName_01", name);
        button->set_text("T_Exp_00",
                         game.ui->layout_text(lobby_layout, unlocked ? mode.explainLabel : mode.lockedLabel));
        button->set_frame(unlocked ? "Valid" : "Invalid", 5.0f);
        button->set_frame("UnSelect", 5.0f);
        button->play("Loop");
    }
}

void LobbyScene::select_mode(SplatGame& game, int index)
{
    const auto& modes = battle_modes();
    index = std::clamp(index, 0, int(modes.size()) - 1);
    if (lobby)
    {
        if (index != selected)
            if (ui::LayoutInstance* old = lobby->part(button_name(selected)))
                old->play("UnSelect");
        if (ui::LayoutInstance* now = lobby->part(button_name(index)))
            now->play("Select");
    }
    selected = index;
    const ModeInfo& mode = modes[size_t(selected)];
    const std::string ruleKey = mode.mode == BattleMode::Ranked ? "ranked_rule" : "regular_rule";
    game.session.mode = mode.mode;
    game.session.rule = game.config_or(ruleKey, mode.defaultRule);
    refresh_texts(game);
}

void LobbyScene::refresh_texts(SplatGame& game)
{
    const std::string map = game.session.map.empty() ? game.config_or("map", "") : game.session.map;
    const std::u16string stage = game.ui->common("VSStageName", stage_label(map));
    const std::u16string rule = game.ui->common("VSRuleName", game.session.rule);
    if (lobby)
        set_match_texts(*lobby, stage, rule);
    if (matching)
    {
        set_match_texts(*matching, stage, rule);
        ui::fill_player_status(*game.ui, *matching, matching_layout, game.profile,
                               game.session.mode == BattleMode::Ranked);
    }
}

void LobbyScene::update_lobby_input(SplatGame& game, Engine& engine)
{
    if (const int dir = vertical_input(engine))
        select_mode(game, selected + dir);

    if (!confirm_pressed(engine))
        return;

    const ModeInfo& mode = battle_modes()[size_t(selected)];
    if (!mode_unlocked(mode, game.profile))
    {
        if (lobby)
            if (ui::LayoutInstance* button = lobby->part(button_name(selected)))
                button->play("Invalid");
        return;
    }
    phase = Phase::LeavingLobby;
    timer = 0.0f;
    if (lobby)
        if (ui::LayoutInstance* button = lobby->part(button_name(selected)))
            button->play("Decide");
    if (!lobby || !lobby->play("Out"))
        begin_matching(game);
}

void LobbyScene::begin_matching(SplatGame& game)
{
    phase = Phase::Matching;
    timer = 0.0f;
    nextJoin = 0.4f;
    const std::string map = game.session.map.empty() ? game.config_or("map", "") : game.session.map;
    game.session.reset(game.session.mode, game.session.rule, map);

    RosterEntry self;
    self.local = true;
    self.name = game.config_or("name", "You");
    self.profile = game.profile;
    game.session.join(self);

    const int fill = std::clamp(std::stoi(game.config_or("fill_players", "7")), 0, MatchSession::max_players - 1);
    fillTarget = 1 + fill;

    refresh_texts(game);
    if (!matching)
        return;
    matching->play("In");
    matching->play("Loop");
    matching->play("WaitA");
}

void LobbyScene::fill_local_players(SplatGame& game)
{
    if (game.session.count() >= fillTarget || timer < nextJoin)
        return;
    const int number = game.session.count() + 1;
    RosterEntry bot;
    bot.name = "Player " + std::to_string(number);
    std::uniform_int_distribution<int> level(1, max_level);
    std::uniform_real_distribution<float> progress(0.0f, 1.0f);
    bot.profile.level = level(rng);
    bot.profile.levelProgress = progress(rng);
    game.session.join(bot);
    std::uniform_real_distribution<float> gap(join_min_seconds, join_max_seconds);
    nextJoin = timer + gap(rng);
}

void LobbyScene::sync_slots(SplatGame& game)
{
    if (!matching || game.session.revision() == shownRevision)
        return;
    shownRevision = game.session.revision();
    for (int i = 0; i < MatchSession::max_players; ++i)
    {
        const auto& entry = game.session.slot(i);
        ui::LayoutInstance* card = matching->part(slot_name(i));
        if (ui::PaneState* pane = matching->pane(slot_name(i)))
            pane->visible = true;
        if (!card)
            continue;
        const auto set_alpha = [&](const char* name, float a)
        {
            if (ui::PaneState* p = card->pane(name))
                p->alpha = a;
        };
        if (!entry)
        {
            if (slotShown[size_t(i)])
                card->play("Out");
            else
            {
                set_alpha("P_Base_01", 1.0f);
                set_alpha("T_Wait_00", 1.0f); 
                set_alpha("N_All_00", 0.0f);
            }
            slotShown[size_t(i)] = false;
            continue;
        }
        ui::fill_matching_slot(*game.ui, *card, *entry);
        if (!slotShown[size_t(i)])
        {
            slotShown[size_t(i)] = true;
            card->play("WaitOff");
            card->play("In");
            card->play("Loop");
            if (entry->local)
                card->play("YourName");
        }
    }
}

void LobbyScene::on_update(GameCtrl& game, Engine& engine, float delta)
{
    GameState::on_update(game, engine, delta);
    auto& game_ = dynamic_cast<SplatGame&>(game);
    timer += delta;

    switch (phase)
    {
        case Phase::Lobby:
            if (game_.overlay->clear())
                update_lobby_input(game_, engine);
            break;
        case Phase::LeavingLobby:
            if (!lobby || !lobby->is_playing("Out"))
                begin_matching(game_);
            break;
        case Phase::Matching:
            fill_local_players(game_);
            if (game_.session.count() >= fillTarget && timer >= nextJoin)
            {
                phase = Phase::Starting;
                timer = 0.0f;
                if (matching)
                {
                    matching->stop("WaitA");
                    matching->play("Start");
                }
            }
            break;
        case Phase::Starting:
            if (timer >= start_hold_seconds)
            {
                phase = Phase::Leaving;
                game_.roster = game_.session.roster();
                game_.overlay->cover(true, std::stof(game_.config_or("loading_hold", "1.5")));
            }
            break;
        case Phase::Leaving:
            if (game_.overlay->covered())
                game_.load_new_state(std::make_unique<MatchScene>());
            break;
    }

    if (phase != Phase::Lobby && phase != Phase::LeavingLobby)
        sync_slots(game_);

    if (background)
        background->update(delta);
    if (lobby && (phase == Phase::Lobby || phase == Phase::LeavingLobby))
    {
        lobby->update(delta);
        scroll_mode_list(*lobby, selected, listOffset, delta * 12.0f);
    }
    if (matching && phase != Phase::Lobby && phase != Phase::LeavingLobby)
        matching->update(delta);

    graphics::update_camera(engine);
}

void LobbyScene::on_fixed_update(GameCtrl& game, Engine& engine, float delta) {}

void LobbyScene::on_render(GameCtrl& game, Engine& engine, float delta)
{
    auto& r = engine.renderer();
    if (background)
        background->draw(r);
    if (lobby && (phase == Phase::Lobby || phase == Phase::LeavingLobby))
        lobby->draw(r);
    if (matching && phase != Phase::Lobby && phase != Phase::LeavingLobby)
        matching->draw(r);
}
