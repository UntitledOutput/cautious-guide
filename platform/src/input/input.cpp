#include "input/input.hpp"

#include <imgui.h>
#include <SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

using namespace input;

namespace
{
    constexpr float stick_deadzone = 0.15f;
}

Input::~Input() { close_pad(); }

void Input::begin_frame()
{
    mouseDelta = {};
    padMotion.begin_frame();

    keysPressed.fill(false);
    keysReleased.fill(false);
    mousePressed.fill(false);
    mouseReleased.fill(false);
}

void Input::handle_event(const SDL_Event& e)
{
    switch (e.type)
    {
        case SDL_KEYDOWN:
        case SDL_KEYUP:
        {
            if (e.key.repeat)
                break;

            const auto sc = e.key.keysym.scancode;
            if (sc >= keys.size())
                break;

            const bool down = e.type == SDL_KEYDOWN;
            if (down && !keys[sc])
                keysPressed[sc] = true;
            if (!down && keys[sc])
                keysReleased[sc] = true;
            keys[sc] = down;
            break;
        }

        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP:
        {
            const u8 b = e.button.button;
            if (b >= mouseButtons.size())
                break;

            const bool down = e.type == SDL_MOUSEBUTTONDOWN;
            if (down && !mouse_captured && ImGui::GetIO().WantCaptureMouse)
                break;
            if (down && !mouseButtons[b])
                mousePressed[b] = true;
            if (!down && mouseButtons[b])
                mouseReleased[b] = true;
            mouseButtons[b] = down;
            break;
        }

        case SDL_MOUSEMOTION:
            if (!mouse_captured && ImGui::GetIO().WantCaptureMouse)
                break;
            mouseDelta.x += float(e.motion.xrel);
            mouseDelta.y += float(e.motion.yrel);
            break;

        case SDL_CONTROLLERDEVICEADDED:
            if (!pad)
                open_pad(e.cdevice.which);
            break;

        case SDL_CONTROLLERDEVICEREMOVED:
            if (pad && e.cdevice.which == SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad)))
                close_pad();
            break;

        case SDL_CONTROLLERSENSORUPDATE:
        {
            if (!pad || e.csensor.which != SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad)))
                break;
            const math::vec3 value{e.csensor.data[0], e.csensor.data[1], e.csensor.data[2]};
            const u64 time = e.csensor.timestamp_us ? e.csensor.timestamp_us : u64(e.csensor.timestamp) * 1000;
            if (e.csensor.sensor == SDL_SENSOR_GYRO)
                padMotion.add_gyro(value, time);
            else if (e.csensor.sensor == SDL_SENSOR_ACCEL)
                padMotion.add_accel(value, time);
            break;
        }

        case SDL_WINDOWEVENT:

            if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST)
            {
                keys.fill(false);
                mouseButtons.fill(false);
                set_rumble(0.0f, 0.0f);
                focused = false;
            }
            else if (e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED)
                focused = true;
            break;
    }
}

bool Input::pad_down(u8 button) const
{
    return pad && SDL_GameControllerGetButton(pad, SDL_GameControllerButton(button));
}

float Input::pad_axis_raw(u8 axis) const
{
    if (!pad)
        return 0.0f;

    return std::clamp(SDL_GameControllerGetAxis(pad, SDL_GameControllerAxis(axis)) / 32767.0f, -1.0f, 1.0f);
}

float Input::pad_axis(u8 axis) const
{
    float v = pad_axis_raw(axis);
    float mag = std::abs(v);
    if (mag < stick_deadzone)
        return 0.0f;

    return std::copysign((mag - stick_deadzone) / (1.0f - stick_deadzone), v);
}

void Input::set_mouse_captured(bool captured)
{
    ImGuiIO& io = ImGui::GetIO();

    SDL_SetRelativeMouseMode(captured ? SDL_TRUE : SDL_FALSE);

    if (captured)
    {
        io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
    }
    else
    {
        io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
    }
    mouse_captured = captured;
}

void Input::toggle_mouse_captured() { set_mouse_captured(!mouse_captured); }

void Input::set_rumble(float low, float high)
{
    constexpr u32 longest = 250;
    if (!pad || !focused)
        return;
    const auto level = [](float share) { return u16(std::lround(std::clamp(share, 0.0f, 1.0f) * 65535.0f)); };
    SDL_GameControllerRumble(pad, level(low), level(high), longest);
}

void Input::open_pad(int deviceIndex)
{
    pad = SDL_GameControllerOpen(deviceIndex);
    padMotion.clear();
    if (pad && SDL_GameControllerHasSensor(pad, SDL_SENSOR_GYRO) && SDL_GameControllerHasSensor(pad, SDL_SENSOR_ACCEL))
        for (const SDL_SensorType sensor : {SDL_SENSOR_GYRO, SDL_SENSOR_ACCEL})
            SDL_GameControllerSetSensorEnabled(pad, sensor, SDL_TRUE);
}

void Input::close_pad()
{
    if (pad)
    {
        SDL_GameControllerRumble(pad, 0, 0, 0);
        SDL_GameControllerClose(pad);
    }
    pad = nullptr;
    padMotion.clear();
}
