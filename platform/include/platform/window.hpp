#pragma once
#include "core/types.hpp"

#include <string>

namespace input
{
    class Input;
}

struct SDL_Window;
typedef void* SDL_GLContext;

struct WindowDescription
{
    std::string title;
    int width = 1280;
    int height = 720;

    bool vsync = true;
    bool resizable = true;
};

class Window
{
public:
    explicit Window(const WindowDescription& desc);
    ~Window();

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    void poll_events(input::Input& in);
    void render_ui();
    void present();

    bool should_close() const { return _should_close; }

    bool was_resized() const { return _resized; }

    int framebuffer_width() const { return fb_width; }

    int framebuffer_height() const { return fb_height; }

    SDL_Window* get_handle() const { return _window; }

private:
    SDL_Window* _window = nullptr;
    SDL_GLContext _context = nullptr;

    bool _should_close = false;
    ;
    bool _resized = false;

    int fb_width = 0;
    int fb_height = 0;

    void destroy();
};
