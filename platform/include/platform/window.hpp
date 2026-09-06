#pragma once
#include "core/types.hpp"

#include <string>

namespace input
{
    class Input;
}

struct SDL_Window;
struct SDL_Renderer;

enum class WindowApi : u8
{
    OpenGL,
    Metal,
    SdlRenderer
};

struct WindowDescription
{
    std::string title;
    int width = 1280;
    int height = 720;

    bool vsync = true;
    bool resizable = true;

    WindowApi api = WindowApi::OpenGL;
};

class Window
{
public:
    explicit Window(const WindowDescription& desc);
    ~Window();

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    void poll_events(input::Input& in);
    void begin_ui_frame();
    void render_ui();
    void present();

    bool should_close() const { return _should_close; }

    bool was_resized() const { return _resized; }

    int framebuffer_width() const { return fb_width; }

    int framebuffer_height() const { return fb_height; }

    SDL_Window* get_handle() const { return _window; }

    WindowApi api() const { return _api; }

private:
    SDL_Window* _window = nullptr;
    SDL_Renderer* _renderer = nullptr;
    WindowApi _api = WindowApi::OpenGL;

    bool _should_close = false;
    bool _resized = false;

    int fb_width = 0;
    int fb_height = 0;

    void update_drawable_size();
    void destroy();
};
