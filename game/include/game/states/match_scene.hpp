#pragma once
#include "ecs/entity.hpp"
#include "game/map/map.hpp"
#include "game/map/map_scene.hpp"
#include "game/scene_camera.hpp"
#include "game/states/game_state.hpp"
#include "game/ui/match_hud.hpp"
#include "game/ui/match_intro.hpp"
#include "game/ui/match_result.hpp"

#include <array>
#include <future>
#include <memory>
#include <string>
#include <vector>

struct SplatGame;

class MatchScene : public GameState
{
public:
    void on_enter(GameCtrl& game, Engine& engine) override;
    void on_exit(GameCtrl& game, Engine& engine) override;
    void on_update(GameCtrl& game, Engine& engine, float delta) override;
    void on_fixed_update(GameCtrl& game, Engine& engine, float delta) override;
    void on_render(GameCtrl& game, Engine& engine, float delta) override;

    bool holdOpening = false;

private:
    enum class Phase
    {
        Loading,
        Intro,
        Preview,
        Countdown,
        Playing,
        Finishing,
        Results,
        Leaving
    };

    void draw_tweak_window(SplatGame& game, Engine& engine);
    void update_loading(SplatGame& game, Engine& engine);
    void finish_loading(SplatGame& game, Engine& engine);
    void spawn_player(SplatGame& game, Engine& engine, size_t index);
    void apply_ui_palette();
    void lock_players(Engine& engine, bool locked);
    void end_intro(Engine& engine);
    void show_results(SplatGame& game, Engine& engine);
    void update_flow(SplatGame& game, Engine& engine, float delta);
    void update_readiness(SplatGame& game, float delta);
    bool players_ready(const SplatGame& game) const;

    std::vector<ecs::Entity> _balls;
    int _ballCount = 200;
    float _restitution = 0.2f;
    int _groundHits = 0;
    int debugImage = 0;
    std::unique_ptr<ui::MatchHud> hud;
    ui::HudInput hudInput;
    std::vector<graphics::CameraAnimData> introCameras;
    bool introPlaying = false;
    float introSeconds = 0.0f;
    StageResources stage;
    std::unique_ptr<ui::MatchIntro> intro;
    std::unique_ptr<ui::MatchResult> result;
    Phase phase = Phase::Loading;
    std::future<MapPrefetch> loader;
    MapScene loadedMap;
    std::unique_ptr<MapBuild> build;
    size_t spawnIndex = 0;
    std::array<int, 2> spawnSlot{0, 0};
    TeamColors teamColors;
    ecs::Entity localPlayer = ecs::null_entity;
    float loadBudgetMs = 6.0f;
    ecs::Entity cameraEntity = ecs::null_entity;
    std::string mapName;
    int loadStep = 0;
    float phaseTime = 0.0f;
    float matchSeconds = 180.0f;
    float timeLeft = 180.0f;
    float sinceLoad = 0.0f;
    float joinTimeout = 20.0f;
    float remoteReadySeconds = 0.0f;
    bool allowIntroSkip = false;
    int localTeam = 0;
    ecs::Entity mapEntity = ecs::null_entity;
    std::vector<ui::NameTagTarget> nameTargets;
};
