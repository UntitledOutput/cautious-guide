#pragma once
#include "core/types.hpp"

#include <string>

namespace input
{
    class Input;
}

struct SDL_Window;
struct SDL_Renderer;
union SDL_Event;

enum class WindowApi : u8
{
    OpenGL,
    Metal,
    Deko3d, // the Switch screen without an SDL window
    SdlRenderer
};

struct WindowDescription
{
    std::string title;
    int width = 960;
    int height = 540;

    bool vsync = true;
    bool resizable = true;
    bool hidden = false;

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

    // what the mouse moves over and not the pixels behind it
    void logical_size(int& width, int& height) const;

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

    // the Switch path fills ImGui in by hand
    u64 lastFrame = 0;
    void begin_console_frame();
    void console_touch(const SDL_Event& e);

    void update_drawable_size();
    void destroy();
};
