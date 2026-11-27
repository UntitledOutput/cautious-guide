#pragma once
#pragma once

#include "input/action_map.hpp"

#include <SDL.h>

struct SplatActions
{
    input::ActionId shoot, jump, swim, sub, special, map, move, look;
    input::ActionId ui_press;

    void register_with(input::ActionMap& m)
    {
        shoot = m.add("shoot", input::ActionKind::Button);
        jump = m.add("jump", input::ActionKind::Button);
        swim = m.add("swim", input::ActionKind::Button);
        sub = m.add("sub", input::ActionKind::Button);
        special = m.add("special", input::ActionKind::Button);
        map = m.add("map", input::ActionKind::Button);
        move = m.add("move", input::ActionKind::Axis2D);
        look = m.add("look", input::ActionKind::Axis2D);
        ui_press = m.add("ui_press", input::ActionKind::Button);
    }

    void default_bindings(input::ActionMap& m)
    {
        using S = input::Binding::Source;
        m.bind(move, {S::Key, SDL_SCANCODE_D, 1.0f, 0});
        m.bind(move, {S::Key, SDL_SCANCODE_A, -1.0f, 0});
        m.bind(move, {S::Key, SDL_SCANCODE_W, 1.0f, 1});
        m.bind(move, {S::Key, SDL_SCANCODE_S, -1.0f, 1});

        m.bind(move, {S::Key, SDL_SCANCODE_RIGHT, 1.0f, 0});
        m.bind(move, {S::Key, SDL_SCANCODE_LEFT, -1.0f, 0});
        m.bind(move, {S::Key, SDL_SCANCODE_UP, 1.0f, 1});
        m.bind(move, {S::Key, SDL_SCANCODE_DOWN, -1.0f, 1});

        m.bind(move, {S::PadAxis, SDL_CONTROLLER_AXIS_LEFTX, 1.0f, 0});
        m.bind(move, {S::PadAxis, SDL_CONTROLLER_AXIS_LEFTY, -1.0f, 1});
        m.bind(look, {S::PadAxis, SDL_CONTROLLER_AXIS_RIGHTX, 1.0f, 0});
        m.bind(look, {S::PadAxis, SDL_CONTROLLER_AXIS_RIGHTY, 1.0f, 1});

        m.bind(shoot, {S::MouseButton, SDL_BUTTON_LEFT});
        m.bind(shoot, {S::PadAxis, SDL_CONTROLLER_AXIS_TRIGGERRIGHT});
        m.bind(swim, {S::Key, SDL_SCANCODE_LSHIFT});
        m.bind(swim, {S::PadAxis, SDL_CONTROLLER_AXIS_TRIGGERLEFT});
        m.bind(jump, {S::Key, SDL_SCANCODE_SPACE});
        m.bind(jump, {S::PadButton, SDL_CONTROLLER_BUTTON_X});

        m.bind(ui_press, {S::Key, SDL_SCANCODE_RETURN});
        m.bind(ui_press, {S::Key, SDL_SCANCODE_SPACE});
        m.bind(ui_press, {S::PadButton, SDL_CONTROLLER_BUTTON_A});
    }
};
