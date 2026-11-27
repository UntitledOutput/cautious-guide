#include "platform/window.hpp"

#include "input/input.hpp"

#include <imgui.h>
#include <imgui_impl_sdl2.h>
#include <imgui_impl_sdlrenderer2.h>
#include <SDL.h>
#include <SDL_metal.h>

#include <stdexcept>

Window::Window(const WindowDescription& desc) : _api(desc.api)
{
    if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0)
        throw std::runtime_error(SDL_GetError());

    u32 flags = SDL_WINDOW_ALLOW_HIGHDPI;
    if (desc.resizable)
        flags |= SDL_WINDOW_RESIZABLE;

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

#ifndef _WIN32
    if (!desc.icon.empty())
    {
        if (SDL_Surface* icon = SDL_LoadBMP(desc.icon.c_str()))
        {
            SDL_SetWindowIcon(_window, icon);
            SDL_FreeSurface(icon);
        }
    }
#endif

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
    }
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
    }
}

void Window::poll_events(input::Input& in)
{
    _resized = false;
    SDL_Event e;
    while (SDL_PollEvent(&e))
    {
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
}

void Window::begin_ui_frame()
{
    if (_api == WindowApi::SdlRenderer)
        ImGui_ImplSDLRenderer2_NewFrame();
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
