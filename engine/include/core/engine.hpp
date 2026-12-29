#pragma once
#include "capture/gif_recorder.hpp"
#include "core/game_ctrl.hpp"
#include "core/systems.hpp"
#include "core/types.hpp"
#include "ecs/world.hpp"
#include "graphics/model.hpp"
#include "graphics/render.hpp"
#include "input/action_map.hpp"
#include "input/input.hpp"
#include "io/filesystem.hpp"
#include "physics/world.hpp"
#include "platform/window.hpp"

#include <functional>
#include <map>
#include <memory>
#include <tuple>

#include "audio/audio_system.hpp"
#include "net/transport.hpp"

struct EngineConfiguration
{
    WindowDescription window;
    graphics::RenderConfiguration renderer;
    filesys::FilesystemConfiguration filesystem;
    double tick_rate = 60.0;
};

class Engine
{
public:
    explicit Engine(EngineConfiguration cfg);
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    graphics::RenderMgr& renderer() const { return *_renderMgr; }

    filesys::FilesystemOperator& filesystem() const { return *_filesystem; }

    input::Input& input() const { return *_input; }

    input::ActionMap& actions() const { return *_actions; }

    Window& window() const { return *_window; }

    graphics::ModelCache& models() const { return *_models; }

    physics::PhysicsWorld& physics() const { return *_physics; }

    ecs::World& world() const { return *_world; }

    net::NetworkTransport& network() const { return *_network; }

    audio::AudioSystem& audio() const { return *_audio; }

    GameCtrl& game() const {return *_game;}

    int start(GameCtrl& game);

    void quit() { _running = false; }

    void regen_world();

    int frame_count() const { return _frame_count; }

    float time() const { return _frame_time; }

    graphics::GifRecorder& gif() const
    {
        if (!_gif)
            _gif = std::make_unique<graphics::GifRecorder>();
        return *_gif;
    }

    physics::MeshId collision_mesh(graphics::ModelHandle model, math::vec3 scale = {1, 1, 1});

    void release_model(graphics::ModelHandle model);
    void release_collision_mesh(physics::MeshId id);

    void add_world_hook(std::function<void(ecs::World&)> hook);

    core::SystemRegistry& systems() { return _systems; }

    float tick_alpha() const { return _tick_alpha; }

    void set_time_scale(double scale) { _time_scale = scale; }

private:
    void setup_file_operators();

    struct SDLContext
    {
        SDLContext();
        ~SDLContext();
        SDLContext(const SDLContext&) = delete;
        SDLContext& operator=(const SDLContext&) = delete;

        std::unique_ptr<input::PadThread> pads;
    };

    EngineConfiguration _cfg;
    SDLContext _sdl;

    std::unique_ptr<filesys::FilesystemOperator> _filesystem;
    std::unique_ptr<Window> _window;
    std::unique_ptr<input::Input> _input;
    std::unique_ptr<::input::ActionMap> _actions;
    std::unique_ptr<graphics::RenderMgr> _renderMgr;
    mutable std::unique_ptr<graphics::GifRecorder> _gif;
    std::unique_ptr<net::NetworkTransport> _network;
    std::unique_ptr<audio::AudioSystem> _audio;

    std::unique_ptr<graphics::ModelCache> _models;
    std::unique_ptr<ecs::World> _world;
    std::unique_ptr<physics::PhysicsWorld> _physics = std::make_unique<physics::PhysicsWorld>();
    std::shared_ptr<physics::MeshCache> _physicsMeshes = std::make_shared<physics::MeshCache>();
    std::map<std::tuple<graphics::ModelHandle, float, float, float>, physics::MeshId> _modelColliders;

    std::vector<std::function<void(ecs::World&)>> _worldHooks;
    core::SystemRegistry _systems;
    float _tick_alpha = 1.0f;
    double _time_scale = 1.0;

    int _frame_count = 0;
    float _frame_time = 0;
    bool _running = true;

    GameCtrl* _game = nullptr;
};
