#pragma once
#include "ecs/entity.hpp"
#include "game/map/map_scene.hpp"
#include "game/scene_camera.hpp"
#include "game/states/game_state.hpp"
#include "game/ui/match_hud.hpp"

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

private:
    void draw_tweak_window(SplatGame& game, Engine& engine);

    std::vector<ecs::Entity> _balls;
    int _ballCount = 200;
    float _restitution = 0.2f;
    int _groundHits = 0;
    int debugImage = 0;
    std::unique_ptr<ui::MatchHud> hud;
    ui::HudInput hudInput;
    std::vector<graphics::CameraAnimData> introCameras;
    bool introPlaying = false;
    StageResources stage;
};
