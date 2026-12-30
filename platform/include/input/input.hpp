#pragma once
#include "core/types.hpp"
#include "input/pad_motion.hpp"
#include "input/pad_thread.hpp"
#include "math/vector.hpp"

#include <array>
#include <memory>

union SDL_Event;

namespace input
{
    class SwitchPad;

    class Input
    {
    public:
        explicit Input(PadThread* pads = nullptr);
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
        int pad_type() const;

        const PadMotion& motion() const { return padMotion; }

        void set_rumble(float low, float high);

    private:
        void open_pad(int deviceIndex);
        void close_pad();
        int pad_id() const;

        std::array<bool, 512> keys{}, keysPressed{}, keysReleased{};
        std::array<bool, 8> mouseButtons{}, mousePressed{}, mouseReleased{};
        math::vec2 mouseDelta{};

        PadThread* pads = nullptr;
        PadState padState;
        SDL_GameController* pad = nullptr;
        PadMotion padMotion;
#ifdef __SWITCH__
        std::unique_ptr<SwitchPad> switchPad;
#endif

        bool mouse_captured = false;
        bool focused = true;
    };
}
