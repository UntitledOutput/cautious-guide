#pragma once

#ifdef __SWITCH__

#include "core/types.hpp"

#include <array>
#include <chrono>

// the whole of switch.h has a PadState too
extern "C"
{
#include <switch/result.h>
#include <switch/services/hid.h>
}

namespace input
{
    class PadMotion;

    // SDL has no motion on the Switch and its rumble never reaches the first player
    class SwitchPad
    {
    public:
        SwitchPad();
        ~SwitchPad();
        SwitchPad(const SwitchPad&) = delete;
        SwitchPad& operator=(const SwitchPad&) = delete;

        void update(PadMotion& motion);
        void rumble(u16 low, u16 high, u32 milliseconds);

    private:
        enum Style
        {
            Handheld,
            Pro,
            Pair,
            Left,
            Right,
            StyleCount
        };

        static constexpr size_t most_sides = 2;

        struct Device
        {
            std::array<HidSixAxisSensorHandle, most_sides> sensors{};
            std::array<HidVibrationDeviceHandle, most_sides> motors{};
            int sides = 0;
            bool canSense = false, canRumble = false;
        };

        static int held_style();
        void read_motion(PadMotion& motion);
        void send_rumble(float low, float high);

        std::array<Device, StyleCount> devices;
        int style = -1;

        // motion
        u64 lastSample = 0;
        u64 clock = 0; // nanoseconds

        // rumble
        std::chrono::steady_clock::time_point rumbleEnd;
        bool rumbling = false;
    };
}

#endif
