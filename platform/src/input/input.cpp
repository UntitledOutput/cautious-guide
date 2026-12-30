#include "input/input.hpp"
#include "input/switch_pad.hpp"

#include <imgui.h>
#include <SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

using namespace input;

namespace
{
    constexpr float stick_deadzone = 0.15f;

#ifdef __SWITCH__
    // SDL goes by where the buttons are but A should be the one that says A
    constexpr const char* switch_buttons =
        "000038f853776974636820436f6e7400,Switch Controller,a:b0,b:b1,x:b2,y:b3,back:b11,start:b10,"
        "dpleft:b12,dpup:b13,dpright:b14,dpdown:b15,leftshoulder:b6,rightshoulder:b7,leftstick:b4,rightstick:b5,"
        "lefttrigger:b8,righttrigger:b9,leftx:a0,lefty:a1,rightx:a2,righty:a3,";
#endif
}

Input::Input(PadThread* pads) : pads(pads)
{
#ifdef __SWITCH__
    SDL_GameControllerAddMapping(switch_buttons);
    switchPad = std::make_unique<SwitchPad>();
#endif
}

Input::~Input() { close_pad(); }

void Input::begin_frame()
{
    mouseDelta = {};
    padMotion.begin_frame();
#ifdef __SWITCH__
    switchPad->update(padMotion);
#endif
    if (pads)
    {
        const PadState now = pads->state();
        if (now.id != padState.id)
            padMotion.clear();
        padState = now;
    }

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
            if (!pads && !pad)
                open_pad(e.cdevice.which);
            break;

        case SDL_CONTROLLERDEVICEREMOVED:
            if (pad && e.cdevice.which == pad_id())
                close_pad();
            break;

        case SDL_CONTROLLERSENSORUPDATE:
        {
            if (pad_id() < 0 || e.csensor.which != pad_id())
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

int Input::pad_id() const
{
    if (pads)
        return padState.id;
    return pad ? SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad)) : -1;
}

int Input::pad_type() const
{
    if (pads)
        return padState.type;
    return pad ? SDL_GameControllerGetType(pad) : SDL_CONTROLLER_TYPE_UNKNOWN;
}

bool Input::pad_down(u8 button) const
{
    if (pads)
        return padState.down(button);
    return pad && SDL_GameControllerGetButton(pad, SDL_GameControllerButton(button));
}

float Input::pad_axis_raw(u8 axis) const
{
    const i16 value = pads  ? padState.axis(axis)
                      : pad ? SDL_GameControllerGetAxis(pad, SDL_GameControllerAxis(axis))
                            : i16(0);
    return std::clamp(value / 32767.0f, -1.0f, 1.0f);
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
    if (pad_id() < 0 || !focused)
        return;
    const auto level = [](float share) { return u16(std::lround(std::clamp(share, 0.0f, 1.0f) * 65535.0f)); };
#ifdef __SWITCH__
    switchPad->rumble(level(low), level(high), longest);
#else
    if (pads)
        pads->rumble(level(low), level(high), longest);
    else
        SDL_GameControllerRumble(pad, level(low), level(high), longest);
#endif
}

void Input::open_pad(int deviceIndex)
{
    pad = open_controller(deviceIndex);
    padMotion.clear();
}

void Input::close_pad()
{
    if (pad)
    {
#ifndef __SWITCH__
        SDL_GameControllerRumble(pad, 0, 0, 0);
#endif
        SDL_GameControllerClose(pad);
    }
    pad = nullptr;
    padMotion.clear();
}
