#include "input/pad_thread.hpp"

#include <SDL.h>

#include <chrono>
#include <stdexcept>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

using namespace input;

namespace
{
    constexpr auto poll_interval = std::chrono::milliseconds(1);

    void handle_system_messages()
    {
#ifdef _WIN32
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
#endif
    }
}

SDL_GameController* input::open_controller(int deviceIndex)
{
    SDL_GameController* pad = SDL_GameControllerOpen(deviceIndex);
    if (pad && SDL_GameControllerHasSensor(pad, SDL_SENSOR_GYRO) && SDL_GameControllerHasSensor(pad, SDL_SENSOR_ACCEL))
        for (const SDL_SensorType sensor : {SDL_SENSOR_GYRO, SDL_SENSOR_ACCEL})
            SDL_GameControllerSetSensorEnabled(pad, sensor, SDL_TRUE);
    return pad;
}

PadThread::PadThread()
{
    static_assert(SDL_CONTROLLER_AXIS_MAX == 6 && SDL_CONTROLLER_BUTTON_MAX <= 32);
    SDL_SetHint(SDL_HINT_AUTO_UPDATE_JOYSTICKS, "0");
    thread = std::thread([this] { run(); });
    started.wait(false);
    if (error.empty())
        return;
    thread.join();
    throw std::runtime_error(error);
}

PadThread::~PadThread()
{
    stopping = true;
    thread.join();
    SDL_ResetHint(SDL_HINT_AUTO_UPDATE_JOYSTICKS);
}

PadState PadThread::state() const
{
    const std::lock_guard lock(mutex);
    return shared;
}

void PadThread::rumble(u16 low, u16 high, u32 milliseconds)
{
    const std::lock_guard lock(mutex);
    wanted = {low, high, milliseconds, true};
}

void PadThread::run()
{
    const bool ready = SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) == 0;
    if (!ready)
        error = SDL_GetError();
    started = true;
    started.notify_one();
    if (!ready)
        return;
    while (!stopping)
    {
        handle_system_messages();
        SDL_JoystickUpdate();
        update_pad();
        read_pad();
        std::this_thread::sleep_for(poll_interval);
    }
    close_pad();
    SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
}

void PadThread::update_pad()
{
    const bool lost = pad && !SDL_GameControllerGetAttached(pad);
    if (lost)
        close_pad();
    const int devices = SDL_NumJoysticks();
    if (!lost && devices == seenDevices)
        return;
    seenDevices = devices;
    for (int i = 0; i < devices && !pad; ++i)
        if (SDL_IsGameController(i))
            pad = open_controller(i);
}

void PadThread::read_pad()
{
    PadState now;
    if (pad)
    {
        now.id = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad));
        now.type = SDL_GameControllerGetType(pad);
        for (int i = 0; i < SDL_CONTROLLER_BUTTON_MAX; ++i)
            if (SDL_GameControllerGetButton(pad, SDL_GameControllerButton(i)))
                now.buttons |= 1u << i;
        for (int i = 0; i < SDL_CONTROLLER_AXIS_MAX; ++i)
            now.axes[size_t(i)] = SDL_GameControllerGetAxis(pad, SDL_GameControllerAxis(i));
    }
    Rumble next;
    {
        const std::lock_guard lock(mutex);
        shared = now;
        next = std::exchange(wanted, {});
    }
    if (pad && next.waiting)
        SDL_GameControllerRumble(pad, next.low, next.high, next.milliseconds);
}

void PadThread::close_pad()
{
    if (pad)
    {
        SDL_GameControllerRumble(pad, 0, 0, 0);
        SDL_GameControllerClose(pad);
    }
    pad = nullptr;
}
