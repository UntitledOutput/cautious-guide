#pragma once
#include "core/types.hpp"
#include "math/vector.hpp"

#include <array>

union SDL_Event;
struct _SDL_GameController;
typedef struct _SDL_GameController SDL_GameController;

namespace input
{
    class Input
    {
    public:
        Input() = default;
        ~Input();
        Input(const Input&) = delete;
        Input& operator=(const Input&) = delete;

        void set_mouse_captured(bool captured);
        void toggle_mouse_captured();

        bool is_mouse_captured() const { return mouse_captured; }

        void begin_frame();
        void handle_event(const SDL_Event& e);

        bool key_down(u16 scancode) const { return keys[scancode]; }

        bool key_press(u16 scancode) const { return keysPressed[scancode]; }

        bool key_release(u16 scancode) const { return keysReleased[scancode]; }

        bool mouse_down(u8 button) const { return mouseButtons[button]; }

        bool mouse_press(u8 button) const { return mousePressed[button]; }

        bool mouse_release(u8 button) const { return mouseReleased[button]; }

        math::vec2 mouse_delta() const { return mouseDelta; }

        bool pad_down(u8 button) const;
        float pad_axis(u8 axis) const;
        float pad_axis_raw(u8 axis) const;

        math::vec3 gyro() const { return gyroRate; }

        void set_rumble(float low, float high);

    private:
        void open_pad(int deviceIndex);
        void close_pad();

        std::array<bool, 512> keys{}, keysPressed{}, keysReleased{};
        std::array<bool, 8> mouseButtons{}, mousePressed{}, mouseReleased{};
        math::vec2 mouseDelta{};

        SDL_GameController* pad = nullptr;
        math::vec3 gyroRate{};
        math::vec3 gyroSum{};
        u32 gyroSamples = 0;

        bool mouse_captured = false;
        bool focused = true;
    };
}
