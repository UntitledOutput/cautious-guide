#include "game/states/lobby_scene.hpp"

#include "core/engine.hpp"
#include "game/game.hpp"
#include "game/states/match_scene.hpp"
#include "game/ui/ui_context.hpp"
#include "graphics/camera.hpp"
#include "scene/transform.hpp"

#include <SDL.h>

#include <string>

namespace
{
    constexpr int roster_size = 8;
    constexpr float start_hold_seconds = 2.5f;
    constexpr float join_min_seconds = 0.35f;
    constexpr float join_max_seconds = 1.1f;

    bool confirm_pressed(Engine& engine)
    {
        return engine.input().key_press(SDL_SCANCODE_RETURN) || engine.input().key_press(SDL_SCANCODE_SPACE) ||
               engine.actions().pressed(engine.actions().find("jump"));
    }

    void set_match_texts(ui::LayoutInstance& layout, const std::u16string& stage, const std::u16string& rule)
    {
        for (const char* p : {"T_Stage_00", "T_Stage_01", "T_Stage_02"})
            layout.set_text(p, stage);
        layout.set_text("T_Rule_00", rule);
    }

    void setup_mode_buttons(ui::LayoutInstance& lobby, ui::UiContext& ui)
    {
        constexpr const char* modes[] = {"cRegular", "cGachi", "cFest"};
        for (int i = 0; i < 5; ++i)
        {
            ui::LayoutInstance* button = lobby.part("L_ModeButton_0" + std::to_string(i));
            if (!button)
                continue;
            if (ui::PaneState* friendBadge = button->pane("N_Friend_00"))
                friendBadge->visible = false;
            if (i < 3)
            {
                button->set_frame("VSGameMode", float(i));
                const std::u16string name = ui.common("VSGameModeName", modes[i]);
                button->set_text("T_ModeName_00", name);
                button->set_text("T_ModeName_01", name);
            }
            button->set_frame(i == 0 ? "Valid" : "Invalid", 5.0f);
            if (i == 0)
                button->play("Select");
            button->play("Loop");
        }
    }
}

void LobbyScene::on_enter(GameCtrl& game, Engine& engine)
{
    GameState::on_enter(game, engine);
    engine.input().set_mouse_captured(false);

    auto& game_ = dynamic_cast<SplatGame&>(game);
    game_.roster.clear();

    auto cam = engine.world().create();
    engine.world().add<graphics::Camera>(cam);
    engine.world().add<scene::Transform>(cam);

    const std::u16string stage = game_.ui->common("VSStageName", stage_label(game_.config_or("map", "")));
    const std::u16string rule = game_.ui->common("VSRuleName", "cPnt");

    background = game_.ui->make("Cmn_BG_00");
    if (background)
    {
        background->play("In");
        background->play("Loop");
    }
    lobby = game_.ui->make("Lby_MainTV_00");
    if (lobby)
    {
        set_match_texts(*lobby, stage, rule);
        setup_mode_buttons(*lobby, *game_.ui);
        lobby->play("In");
        lobby->play("InMain");
    }
    matching = game_.ui->make("Mth_Matching_00");
    if (matching)
    {
        set_match_texts(*matching, stage, rule);
        for (int i = 0; i < roster_size; ++i)
            if (ui::LayoutInstance* slot = matching->part("L_MiiName_0" + std::to_string(i)))
                slot->set_text("T_MiiName_00", u"");
    }

    phase = Phase::Lobby;
    timer = 0.0f;
    joined = 0;
    rng.seed(u32(std::stoul(game_.config_or("lobby_seed", "7"))));
    game_.overlay->reveal();
}

void LobbyScene::on_exit(GameCtrl& game, Engine& engine)
{
    background.reset();
    lobby.reset();
    matching.reset();
}

void LobbyScene::begin_matching(SplatGame& game)
{
    phase = Phase::Matching;
    timer = 0.0f;
    nextJoin = 0.4f;
    if (!matching)
        return;
    matching->play("In");
    matching->play("Loop");
    matching->play("WaitA");
    for (int i = 0; i < roster_size; ++i)
        if (ui::LayoutInstance* slot = matching->part("L_MiiName_0" + std::to_string(i)))
            slot->play("WaitOff");
}

void LobbyScene::join_next(SplatGame& game)
{
    RosterEntry entry;
    entry.local = joined == 0;
    entry.team = joined % 2;
    entry.name = entry.local ? game.config_or("name", "You") : "Player " + std::to_string(joined + 1);
    game.roster.push_back(entry);

    if (matching)
        if (ui::LayoutInstance* slot = matching->part("L_MiiName_0" + std::to_string(joined)))
        {
            slot->set_text("T_MiiName_00", ui::to_u16(entry.name));
            slot->play("In");
            slot->play("Loop");
            if (entry.local)
                slot->play("YourName");
        }
    ++joined;
}

void LobbyScene::on_update(GameCtrl& game, Engine& engine, float delta)
{
    GameState::on_update(game, engine, delta);
    auto& game_ = dynamic_cast<SplatGame&>(game);
    timer += delta;

    switch (phase)
    {
        case Phase::Lobby:
            if (game_.overlay->clear() && confirm_pressed(engine))
            {
                phase = Phase::LeavingLobby;
                timer = 0.0f;
                if (lobby)
                    if (ui::LayoutInstance* button = lobby->part("L_ModeButton_00"))
                        button->play("Decide");
                if (!lobby || !lobby->play("Out"))
                    begin_matching(game_);
            }
            break;
        case Phase::LeavingLobby:
            if (!lobby || !lobby->is_playing("Out"))
                begin_matching(game_);
            break;
        case Phase::Matching:
            if (joined < roster_size && timer >= nextJoin)
            {
                join_next(game_);
                std::uniform_real_distribution<float> gap(join_min_seconds, join_max_seconds);
                nextJoin = timer + gap(rng);
            }
            if (joined >= roster_size && timer >= nextJoin)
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
                game_.overlay->cover(true, std::stof(game_.config_or("loading_hold", "1.5")));
            }
            break;
        case Phase::Leaving:
            if (game_.overlay->covered())
                game_.load_new_state(std::make_unique<MatchScene>());
            break;
    }

    if (background)
        background->update(delta);
    if (lobby && (phase == Phase::Lobby || phase == Phase::LeavingLobby))
        lobby->update(delta);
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
