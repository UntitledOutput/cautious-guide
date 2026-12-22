#include "input/input.hpp"

#include <doctest/doctest.h>
#include <SDL.h>

#include <vector>

namespace
{
    struct TestPad
    {
        TestPad()
        {
            SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
            REQUIRE(SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) == 0);
            SDL_VirtualJoystickDesc desc{};
            desc.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
            desc.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
            desc.naxes = SDL_CONTROLLER_AXIS_MAX;
            desc.nbuttons = SDL_CONTROLLER_BUTTON_MAX;
            desc.userdata = this;
            desc.Rumble = [](void* self, Uint16 low, Uint16 high)
            {
                static_cast<TestPad*>(self)->rumbles.push_back({low, high});
                return 0;
            };
            device = SDL_JoystickAttachVirtualEx(&desc);
            REQUIRE(device >= 0);
        }

        ~TestPad()
        {
            SDL_JoystickDetachVirtual(device);
            SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
        }

        void plug_into(input::Input& in) const
        {
            SDL_Event e{};
            e.type = SDL_CONTROLLERDEVICEADDED;
            e.cdevice.which = device;
            in.handle_event(e);
        }

        void unplug_from(input::Input& in) const
        {
            SDL_Event e{};
            e.type = SDL_CONTROLLERDEVICEREMOVED;
            e.cdevice.which = SDL_JoystickGetDeviceInstanceID(device);
            in.handle_event(e);
        }

        int device = -1;
        std::vector<std::pair<Uint16, Uint16>> rumbles;
    };

    void focus(input::Input& in, bool gained)
    {
        SDL_Event e{};
        e.type = SDL_WINDOWEVENT;
        e.window.event = gained ? SDL_WINDOWEVENT_FOCUS_GAINED : SDL_WINDOWEVENT_FOCUS_LOST;
        in.handle_event(e);
    }
}

TEST_CASE("input: rumble reaches the pad only when it changes")
{
    TestPad pad;
    input::Input in;
    in.set_rumble(1.0f, 1.0f);
    CHECK(pad.rumbles.empty());
    pad.plug_into(in);
    in.set_rumble(1.0f, 0.5f);
    in.set_rumble(1.0f, 0.5f);
    in.set_rumble(2.0f, 0.0f);
    in.set_rumble(0.0f, 0.0f);
    REQUIRE(pad.rumbles.size() == 3);
    CHECK(pad.rumbles[0] == std::pair<Uint16, Uint16>{65535, 32768});
    CHECK(pad.rumbles[1] == std::pair<Uint16, Uint16>{65535, 0});
    CHECK(pad.rumbles[2] == std::pair<Uint16, Uint16>{0, 0});
}

TEST_CASE("input: rumble stops when the window isn't in front, and when the pad goes")
{
    TestPad pad;
    input::Input in;
    pad.plug_into(in);
    in.set_rumble(1.0f, 1.0f);
    focus(in, false);
    REQUIRE(pad.rumbles.size() == 2);
    CHECK(pad.rumbles.back().first == 0);
    in.set_rumble(1.0f, 1.0f);
    CHECK(pad.rumbles.size() == 2);
    focus(in, true);
    in.set_rumble(1.0f, 1.0f);
    CHECK(pad.rumbles.size() == 3);
    pad.unplug_from(in);
    CHECK(pad.rumbles.back().first == 0);
    in.set_rumble(1.0f, 1.0f);
    CHECK(pad.rumbles.back().first == 0);
}
