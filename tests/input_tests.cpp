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
            if (device >= 0)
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

    void sense(input::Input& in, SDL_JoystickID which, SDL_SensorType sensor, math::vec3 value, Uint64 time)
    {
        SDL_Event e{};
        e.type = SDL_CONTROLLERSENSORUPDATE;
        e.csensor.which = which;
        e.csensor.sensor = sensor;
        e.csensor.timestamp_us = time;
        for (int i = 0; i < 3; ++i)
            e.csensor.data[i] = value[i];
        in.handle_event(e);
    }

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

TEST_CASE("input: motion comes only from the pad in use, and ends when it goes")
{
    TestPad pad;
    input::Input in;
    const SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(pad.device);
    const auto turn = [&](SDL_JoystickID which)
    {
        in.begin_frame();
        for (Uint64 i = 1; i <= 10; ++i)
        {
            sense(in, which, SDL_SENSOR_GYRO, {0.0f, 1.0f, 0.0f}, i * 5000);
            sense(in, which, SDL_SENSOR_ACCEL, {0.0f, 9.81f, 0.0f}, i * 5000);
        }
    };
    turn(id);
    CHECK_FALSE(in.motion().active());
    pad.plug_into(in);
    turn(id + 1);
    CHECK_FALSE(in.motion().active());
    turn(id);
    CHECK(in.motion().active());
    CHECK(in.motion().turned() == doctest::Approx(0.045f).epsilon(0.001));
    in.begin_frame();
    CHECK(in.motion().turned() == 0.0f);
    pad.unplug_from(in);
    CHECK_FALSE(in.motion().active());
    CHECK(math::length(in.motion().rate()) == 0.0f);
    pad.plug_into(in);
    turn(id);
    CHECK(in.motion().active());
}

TEST_CASE("input: a pad read on its own thread gives buttons, sticks and rumble, and the next pad takes over")
{
    input::PadThread pads;
    input::Input in(&pads);
    const auto wait = [&](const auto& done)
    {
        for (int i = 0; i < 2000 && !done(); ++i)
        {
            SDL_Delay(1);
            in.begin_frame();
        }
        return done();
    };
    CHECK_FALSE(in.pad_down(SDL_CONTROLLER_BUTTON_A));
    {
        TestPad first;
        REQUIRE(wait([&] { return pads.state().id >= 0; }));
        const int firstId = pads.state().id;
        SDL_Joystick* joystick = SDL_JoystickFromInstanceID(firstId);
        REQUIRE(joystick);
        SDL_JoystickSetVirtualButton(joystick, SDL_CONTROLLER_BUTTON_A, 1);
        SDL_JoystickSetVirtualAxis(joystick, SDL_CONTROLLER_AXIS_LEFTX, 32767);
        CHECK(wait([&] { return in.pad_down(SDL_CONTROLLER_BUTTON_A); }));
        CHECK(wait([&] { return in.pad_axis(SDL_CONTROLLER_AXIS_LEFTX) > 0.9f; }));
        in.set_rumble(1.0f, 0.0f);
        CHECK(wait([&]
                   {
                       SDL_LockJoysticks();
                       const bool any = !first.rumbles.empty();
                       SDL_UnlockJoysticks();
                       return any;
                   }));
        TestPad second;
        SDL_JoystickDetachVirtual(first.device);
        first.device = -1;
        CHECK(wait([&] { return pads.state().id >= 0 && pads.state().id != firstId; }));
        CHECK(wait([&] { return !in.pad_down(SDL_CONTROLLER_BUTTON_A); }));
        second.device = 0;
    }
    CHECK(wait([&] { return pads.state().id < 0; }));
}
