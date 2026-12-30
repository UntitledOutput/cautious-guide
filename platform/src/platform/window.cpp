#include "platform/window.hpp"

#include "input/input.hpp"

#include <imgui.h>
#include <imgui_impl_sdl2.h>
#include <imgui_impl_sdlrenderer2.h>
#include <SDL.h>
#include <SDL_metal.h>

#ifdef __SWITCH__
#include <switch.h>
#endif

#include <algorithm>
#include <stdexcept>

Window::Window(const WindowDescription& desc) : _api(desc.api)
{
    if (desc.hidden)
        SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
    if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0)
        throw std::runtime_error(SDL_GetError());

    // SDL would put its own OpenGL on the screen here so the renderer takes it directly
    if (_api == WindowApi::Deko3d)
    {
        update_drawable_size();
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.BackendPlatformName = "switch";
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_IsTouchScreen;
        return;
    }

    u32 flags = SDL_WINDOW_ALLOW_HIGHDPI;
    if (desc.resizable)
        flags |= SDL_WINDOW_RESIZABLE;
    if (desc.hidden)
        flags |= SDL_WINDOW_HIDDEN;

    if (_api == WindowApi::OpenGL)
    {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 5);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
        SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_FRAMEBUFFER_SRGB_CAPABLE, 1);
#ifndef NDEBUG
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_DEBUG_FLAG);
#endif
        flags |= SDL_WINDOW_OPENGL;
    }
    else if (_api == WindowApi::Metal)
        flags |= SDL_WINDOW_METAL;

    _window = SDL_CreateWindow(desc.title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, desc.width,
                               desc.height, flags);
    if (!_window)
    {
        const std::string error = SDL_GetError();
        destroy();
        throw std::runtime_error(error);
    }

    if (_api == WindowApi::SdlRenderer)
    {
        u32 rendererFlags = SDL_RENDERER_ACCELERATED;
        if (desc.vsync)
            rendererFlags |= SDL_RENDERER_PRESENTVSYNC;
        _renderer = SDL_CreateRenderer(_window, -1, rendererFlags);
        if (!_renderer)
        {
            const std::string error = SDL_GetError();
            destroy();
            throw std::runtime_error(error);
        }
    }

    update_drawable_size();

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    switch (_api)
    {
        case WindowApi::OpenGL:
            ImGui_ImplSDL2_InitForOpenGL(_window, nullptr);
            break;
        case WindowApi::Metal:
            ImGui_ImplSDL2_InitForMetal(_window);
            break;
        case WindowApi::SdlRenderer:
            ImGui_ImplSDL2_InitForSDLRenderer(_window, _renderer);
            ImGui_ImplSDLRenderer2_Init(_renderer);
            begin_ui_frame();
            break;
        case WindowApi::Deko3d:
            break;
    }
    ImGui_ImplSDL2_SetGamepadMode(ImGui_ImplSDL2_GamepadMode_Manual);
}

Window::~Window() { destroy(); }

void Window::update_drawable_size()
{
    switch (_api)
    {
        case WindowApi::OpenGL:
            SDL_GL_GetDrawableSize(_window, &fb_width, &fb_height);
            break;
        case WindowApi::Metal:
            SDL_Metal_GetDrawableSize(_window, &fb_width, &fb_height);
            break;
        case WindowApi::SdlRenderer:
            SDL_GetRendererOutputSize(_renderer, &fb_width, &fb_height);
            break;
        case WindowApi::Deko3d:
#ifdef __SWITCH__
        {
            const bool docked = appletGetOperationMode() == AppletOperationMode_Console;
            fb_width = docked ? 1920 : 1280;
            fb_height = docked ? 1080 : 720;
        }
#endif
            break;
    }
}

void Window::logical_size(int& width, int& height) const
{
    width = fb_width;
    height = fb_height;
    if (_window)
        SDL_GetWindowSize(_window, &width, &height);
}

void Window::poll_events(input::Input& in)
{
    _resized = false;
    SDL_Event e;
    while (SDL_PollEvent(&e))
    {
        if (_api == WindowApi::Deko3d)
            console_touch(e);
        else
            ImGui_ImplSDL2_ProcessEvent(&e);
        in.handle_event(e);

        switch (e.type)
        {
            case SDL_QUIT:
                _should_close = true;
                break;
            case SDL_WINDOWEVENT:
                if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED)
                {
                    _resized = true;
                    update_drawable_size();
                }
                break;
            default:
                break;
        }
    }

    // the screen changes size when the console goes in or out of the dock
    if (_api == WindowApi::Deko3d)
    {
        const int oldWidth = fb_width;
        update_drawable_size();
        _resized = fb_width != oldWidth;
    }
}

void Window::console_touch(const SDL_Event& e)
{
    if (e.type != SDL_FINGERDOWN && e.type != SDL_FINGERUP && e.type != SDL_FINGERMOTION)
        return;

    ImGuiIO& io = ImGui::GetIO();
    io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
    io.AddMousePosEvent(e.tfinger.x * io.DisplaySize.x, e.tfinger.y * io.DisplaySize.y);
    if (e.type != SDL_FINGERMOTION)
        io.AddMouseButtonEvent(0, e.type == SDL_FINGERDOWN);
}

void Window::begin_console_frame()
{
    const u64 now = SDL_GetPerformanceCounter();
    const float elapsed = lastFrame ? float(double(now - lastFrame) / double(SDL_GetPerformanceFrequency())) : 0.0f;
    lastFrame = now;

    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(float(fb_width), float(fb_height));
    io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
    io.DeltaTime = std::max(elapsed, 0.0001f); // ImGui refuses zero
}

void Window::begin_ui_frame()
{
    if (_api == WindowApi::SdlRenderer)
        ImGui_ImplSDLRenderer2_NewFrame();
    if (_api == WindowApi::Deko3d)
        begin_console_frame();
    else
        ImGui_ImplSDL2_NewFrame();
    ImGui::NewFrame();
}

void Window::render_ui()
{
    if (_api != WindowApi::SdlRenderer)
        return;
    ImGui::Render();
    const ImGuiIO& io = ImGui::GetIO();
    SDL_RenderSetScale(_renderer, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
    SDL_SetRenderDrawColor(_renderer, 0, 0, 0, 255);
    SDL_RenderClear(_renderer);
    ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), _renderer);
}

void Window::present()
{
    if (_api != WindowApi::SdlRenderer)
        return;
    SDL_RenderPresent(_renderer);
    begin_ui_frame();
}

void Window::destroy()
{
    if (ImGui::GetCurrentContext())
    {
        if (_renderer)
            ImGui_ImplSDLRenderer2_Shutdown();
        if (_api != WindowApi::Deko3d)
            ImGui_ImplSDL2_Shutdown();
        ImGui::DestroyContext();
    }

    if (_renderer)
        SDL_DestroyRenderer(_renderer);
    if (_window)
        SDL_DestroyWindow(_window);

    _renderer = nullptr;
    _window = nullptr;

    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}
