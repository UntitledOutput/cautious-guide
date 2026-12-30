#include "core/engine.hpp"

#include "core/memory_use.hpp"
#include "core/profiler.hpp"
#include "debug/debug_ui.hpp"
#include "debug/ui_style.hpp"
#include "fx/paint.hpp"
#include "fx/particle.hpp"
#include "graphics/gltf_loader.hpp"
#include "graphics/model.hpp"
#include "graphics/model_renderer.hpp"
#include "graphics/render.hpp"
#include "io/logger.hpp"
#include "scene/transform_system.hpp"

#include <SDL.h>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

static EngineConfiguration resolve_backend(EngineConfiguration cfg)
{
    cfg.renderer.backend = graphics::rhi::Device::resolve(cfg.renderer.backend);
    cfg.window.api = cfg.renderer.backend == graphics::rhi::Backend::Metal    ? WindowApi::Metal
                     : cfg.renderer.backend == graphics::rhi::Backend::Deko3d ? WindowApi::Deko3d
                                                                              : WindowApi::OpenGL;
    cfg.renderer.vsync = cfg.window.vsync;
    return cfg;
}

Engine::Engine(EngineConfiguration cfg)
    : _cfg(resolve_backend(std::move(cfg)))
    , _window(std::make_unique<Window>(_cfg.window))
    , _renderMgr(std::make_unique<graphics::RenderMgr>(_cfg.renderer, *_window))
    , _filesystem(std::make_unique<filesys::FilesystemOperator>(std::move(_cfg.filesystem)))
    , _input(std::make_unique<input::Input>(_sdl.pads.get()))
    , _actions(std::make_unique<input::ActionMap>())
    , _network(std::make_unique<net::NetworkTransport>())
    , _audio(std::make_unique<::audio::AudioSystem>())
{
    debug::prepare_ui_style();
    _window->begin_ui_frame();
    setup_file_operators();

    _models = std::make_unique<graphics::ModelCache>(*_renderMgr, *_filesystem);
    _models->add_loader(graphics::make_gltf_loader());

    graphics::RenderMgr* renderer = _renderMgr.get();
    add_world_hook(
        [renderer](ecs::World& w)
        {
            w.on_remove<fx::PaintableObject>([renderer](ecs::Entity, fx::PaintableObject& p)
                                             { fx::release_paintable(*renderer, p); });
            w.on_remove<fx::ParticleEmitter>([renderer](ecs::Entity, fx::ParticleEmitter& e)
                                             { fx::release_emitter(*renderer, e); });
            w.on_remove<ModelRenderer>(
                [renderer](ecs::Entity, ModelRenderer& mr)
                {
                    if (!mr.ownsOverrides)
                        return;
                    for (graphics::MaterialHandle m : mr.overrides)
                        renderer->destroy_material(m);
                    mr.overrides.clear();
                    mr.ownsOverrides = false;
                });
        });

    _systems.add(
        core::Phase::FixedUpdate, core::order::physics, "physics",
        [](Engine& e, float dt) { e.physics().step(e.world(), dt); }, true);

    _systems.add(core::Phase::Update, core::order::audio, "audio", [](Engine& e, float dt) {
        audio::scene::update_emitters(e.world(),e.audio());
    },true);

    regen_world();
}

Engine::~Engine() = default;

int Engine::start(GameCtrl& game)
{
    this->_game = &game;
    game.on_init(*this);

    const double tick_step = 1.0 / _cfg.tick_rate;
    const double frequency = double(SDL_GetPerformanceFrequency());
    auto previousCtr = SDL_GetPerformanceCounter();
    double acc = 0.0;
    constexpr int gif_frames = 120;
    constexpr bool capture_gif = false;

    prof::Profiler& profiler = prof::Profiler::get();
    const char* backendName = graphics::rhi::backend_name(_renderMgr->backend());
    profiler.note("renderer", _renderMgr->device_name());
    profiler.note("backend", backendName);
    LOG(Info) << string_format("GPU: %s (%s)", _renderMgr->device_name().c_str(), backendName);
    profiler.note("tick_rate", std::to_string(_cfg.tick_rate));
#ifdef NDEBUG
    profiler.note("build", "release");
#else
    profiler.note("build", "debug");
#endif

    prof::MemoryUse memory;
    while (_running)
    {
        profiler.begin_frame();
        auto nowCtr = SDL_GetPerformanceCounter();
        const bool gifRecording = capture_gif && _frame_count < gif_frames;
        const bool videoRecording = _renderMgr->video_recorder().recording();
        double frame = (nowCtr - previousCtr) / frequency;
        if (videoRecording)
            frame = _renderMgr->video_recorder().frame_interval();
        else if (gifRecording)
            frame = gif().frame_interval();
        else
            frame *= _time_scale;

        previousCtr = nowCtr;
        acc += std::min(frame, 0.1 * std::max(_time_scale, 1.0));
        std::optional<prof::Scope> stage(std::in_place, "input");
        _input->begin_frame();
        {
            prof::Scope events("window_events");
            _window->poll_events(*_input);
        }
        _actions->update(*_input);
        if (_input->key_press(SDL_SCANCODE_F9))
        {
            profiler.note("resolution", std::to_string(_window->framebuffer_width()) + "x" +
                                            std::to_string(_window->framebuffer_height()));
            profiler.note("entities", std::to_string(_world->alive_count()));
            const std::string written = profiler.dump("profiles");
            LOG(Info) << string_format("profile written to %s", written.c_str());
        }
        if (_window->should_close())
            _running = false;
        stage.emplace("fixed_update");
        int ticks = 0;
        while (acc >= tick_step)
        {
            ++ticks;
            _actions->begin_tick();
            scene::store_previous_transforms(*_world);
            game.on_fixed_update(*this, tick_step);
            _systems.run(core::Phase::FixedUpdate, *this, float(tick_step));
            _actions->end_tick();
            acc -= tick_step;
        }
        profiler.count("fixed_ticks", double(ticks));
        _tick_alpha = float(acc / tick_step);
        _physics->flush_events();

        stage.emplace("update");
        _renderMgr->update_shaders(float(frame));
        debug::draw_shader_errors(*this);
        game.on_update(*this, frame);
        _audio->update(*this, frame);
        _systems.run(core::Phase::Update, *this, float(frame));
        stage.emplace("render");
        std::optional<prof::GpuScope> gpuFrame(std::in_place, "frame");
        game.on_render(*this, _tick_alpha);
        _systems.run(core::Phase::Render, *this, float(frame));
        stage.emplace("flush");
        _renderMgr->flush();
        stage.emplace("imgui");
        {
            prof::GpuScope imguiGpu("imgui");
            _renderMgr->render_imgui();
        }
        gpuFrame.reset();

        if (capture_gif)
        {
            if (_frame_count < gif_frames)
                gif().capture_frame(*_renderMgr);
            if (_frame_count == gif_frames - 1)
            {
                gif().save("screenshot.gif");
                _running = false;
            }
        }

        // asking for it every frame would slow things down
        if (_frame_count % 30 == 0)
            memory = prof::memory_use();
        constexpr double megabyte = 1024.0 * 1024.0;
        profiler.count("memory_mb", double(memory.used) / megabyte);
        profiler.count("memory_graphics_mb", double(_renderMgr->memory_used()) / megabyte);
        if (memory.limit > 0)
            profiler.count("memory_limit_mb", double(memory.limit) / megabyte);

        stage.emplace("present");
        _renderMgr->present();
        debug::prepare_ui_style();
        _window->begin_ui_frame();
        stage.reset();
        profiler.end_frame();
        _frame_count++;
        _frame_time += float(frame);
    }

    game.on_shutdown(*this);
    return 0;
}

void Engine::regen_world()
{
    _systems.clear_transient();
    _world.reset();
    _world = std::make_unique<ecs::World>();
    for (const auto& hook : _worldHooks)
        hook(*_world);
    _physics = std::make_unique<physics::PhysicsWorld>(_physicsMeshes);
}

void Engine::add_world_hook(std::function<void(ecs::World&)> hook)
{
    if (_world)
        hook(*_world);
    _worldHooks.push_back(std::move(hook));
}

void Engine::release_model(graphics::ModelHandle model)
{
    for (auto it = _modelColliders.begin(); it != _modelColliders.end();)
    {
        if (std::get<0>(it->first) != model)
        {
            ++it;
            continue;
        }
        _physicsMeshes->remove(it->second);
        it = _modelColliders.erase(it);
    }
    _models->release(model);
}

void Engine::release_collision_mesh(physics::MeshId id) { _physicsMeshes->remove(id); }

physics::MeshId Engine::collision_mesh(graphics::ModelHandle model, math::vec3 scale)
{
    const auto key = std::make_tuple(model, scale.x, scale.y, scale.z);
    if (auto it = _modelColliders.find(key); it != _modelColliders.end())
        return it->second;

    const auto& asset = _models->get(model);
    if (!asset.collision)
        throw std::runtime_error("model was loaded with keepCollisionGeometry off");

    std::vector<math::vec3> verts = asset.collision->positions;
    for (auto& v : verts)
        v = v * scale;

    std::vector<u32> idx = asset.collision->indices;
    if (scale.x * scale.y * scale.z < 0.0f)
        for (size_t i = 0; i + 2 < idx.size(); i += 3)
            std::swap(idx[i + 1], idx[i + 2]);

    const auto id = _physicsMeshes->add(std::move(verts), std::move(idx));
    _modelColliders.emplace(key, id);
    return id;
}

Engine::SDLContext::SDLContext()
{
#if _WIN32
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
#endif
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS4_RUMBLE, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5_RUMBLE, "1");
#if _WIN32
    constexpr Uint32 pad_system = 0;
#else
    constexpr Uint32 pad_system = SDL_INIT_GAMECONTROLLER;
#endif
    if (SDL_Init(SDL_INIT_EVENTS | SDL_INIT_TIMER | SDL_INIT_AUDIO | pad_system) != 0)
        throw std::runtime_error(SDL_GetError());
#if _WIN32
    pads = std::make_unique<input::PadThread>();
#endif
}

Engine::SDLContext::~SDLContext()
{
    pads.reset();
    SDL_Quit();
}
