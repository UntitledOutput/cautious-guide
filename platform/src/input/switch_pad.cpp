#ifdef __SWITCH__

#include "input/switch_pad.hpp"

#include "input/pad_motion.hpp"

#include <algorithm>
#include <iterator>

using namespace input;

namespace
{
    struct StyleInfo
    {
        HidNpadIdType id;
        HidNpadStyleTag tag;
        int sides;
    };

    // same order as the styles in the header
    constexpr StyleInfo styles[] = {
        {HidNpadIdType_Handheld, HidNpadStyleTag_NpadHandheld, 2}, {HidNpadIdType_No1, HidNpadStyleTag_NpadFullKey, 2},
        {HidNpadIdType_No1, HidNpadStyleTag_NpadJoyDual, 2},       {HidNpadIdType_No1, HidNpadStyleTag_NpadJoyLeft, 1},
        {HidNpadIdType_No1, HidNpadStyleTag_NpadJoyRight, 1},
    };
}

SwitchPad::SwitchPad()
{
    static_assert(std::size(styles) == StyleCount);
    for (size_t i = 0; i < devices.size(); ++i)
    {
        Device& device = devices[i];
        const StyleInfo& info = styles[i];
        device.sides = info.sides;

        // only a pair of joy cons has a sensor for each side
        const int sensors = i == Pair ? 2 : 1;
        device.canSense = R_SUCCEEDED(hidGetSixAxisSensorHandles(device.sensors.data(), sensors, info.id, info.tag));
        device.canRumble =
            R_SUCCEEDED(hidInitializeVibrationDevices(device.motors.data(), info.sides, info.id, info.tag));

        for (int s = 0; s < sensors && device.canSense; ++s)
            hidStartSixAxisSensor(device.sensors[size_t(s)]);
    }
}

SwitchPad::~SwitchPad()
{
    if (rumbling)
        send_rumble(0.0f, 0.0f);

    for (size_t i = 0; i < devices.size(); ++i)
        for (int s = 0; s < (i == Pair ? 2 : 1) && devices[i].canSense; ++s)
            hidStopSixAxisSensor(devices[i].sensors[size_t(s)]);
}

int SwitchPad::held_style()
{
    // a controller in the hand wins over the ones on the console
    const u32 first = hidGetNpadStyleSet(HidNpadIdType_No1);
    for (int i = Pro; i < StyleCount; ++i)
        if (first & styles[i].tag)
            return i;

    return hidGetNpadStyleSet(HidNpadIdType_Handheld) & HidNpadStyleTag_NpadHandheld ? Handheld : -1;
}

void SwitchPad::update(PadMotion& motion)
{
    const int now = held_style();
    if (now != style)
    {
        if (rumbling)
            send_rumble(0.0f, 0.0f);

        rumbling = false;
        lastSample = 0;
        style = now;
        motion.clear();
    }

    if (rumbling && std::chrono::steady_clock::now() >= rumbleEnd)
    {
        send_rumble(0.0f, 0.0f);
        rumbling = false;
    }

    if (style >= 0)
        read_motion(motion);
}

void SwitchPad::read_motion(PadMotion& motion)
{
    constexpr float gravity = 9.80665f, full_turn = 6.2831853f;
    constexpr u64 usual_gap = 5000000; // nanoseconds for when it isnt given
    const Device& device = devices[size_t(style)];
    if (!device.canSense)
        return;

    // aim with the right one of a pair
    const HidSixAxisSensorHandle sensor = device.sensors[style == Pair ? 1 : 0];
    std::array<HidSixAxisSensorState, 16> samples{};
    const size_t count = hidGetSixAxisSensorStates(sensor, samples.data(), samples.size());

    // the newest one comes first
    for (size_t i = count; i-- > 0;)
    {
        const HidSixAxisSensorState& s = samples[i];
        if (s.sampling_number <= lastSample)
            continue;

        lastSample = s.sampling_number;
        clock += s.delta_time > 0 ? s.delta_time : usual_gap;

        // z points out of the back here but y points out of the front in SDL
        const HidVector& a = s.acceleration;
        const HidVector& g = s.angular_velocity;
        motion.add_accel({-a.x * gravity, -a.z * gravity, a.y * gravity}, clock / 1000);
        motion.add_gyro({g.x * full_turn, g.z * full_turn, -g.y * full_turn}, clock / 1000);
    }
}

void SwitchPad::rumble(u16 low, u16 high, u32 milliseconds)
{
    // it keeps going until told to stop so dont repeat that
    const bool wanted = low > 0 || high > 0;
    if (!wanted && !rumbling)
        return;

    send_rumble(float(low) / 65535.0f, float(high) / 65535.0f);
    rumbling = wanted;
    rumbleEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
}

void SwitchPad::send_rumble(float low, float high)
{
    constexpr float low_pitch = 160.0f, high_pitch = 320.0f;
    if (style < 0 || !devices[size_t(style)].canRumble)
        return;

    const Device& device = devices[size_t(style)];
    std::array<HidVibrationValue, most_sides> values;
    values.fill({low, low_pitch, high, high_pitch});
    hidSendVibrationValues(device.motors.data(), values.data(), device.sides);
}

#endif
