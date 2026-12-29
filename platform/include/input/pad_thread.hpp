#pragma once
#include "core/types.hpp"

#include <array>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>

struct _SDL_GameController;
typedef struct _SDL_GameController SDL_GameController;

namespace input
{
    SDL_GameController* open_controller(int deviceIndex);

    struct PadState
    {
        int id = -1;
        int type = 0;
        u32 buttons = 0;
        std::array<i16, 6> axes{};

        bool down(u8 button) const { return button < 32 && (buttons >> button & 1u) != 0; }
        i16 axis(u8 index) const { return index < axes.size() ? axes[index] : i16(0); }
    };

    class PadThread
    {
    public:
        PadThread();
        ~PadThread();
        PadThread(const PadThread&) = delete;
        PadThread& operator=(const PadThread&) = delete;

        PadState state() const;
        void rumble(u16 low, u16 high, u32 milliseconds);

    private:
        struct Rumble
        {
            u16 low = 0, high = 0;
            u32 milliseconds = 0;
            bool waiting = false;
        };

        void run();
        void update_pad();
        void read_pad();
        void close_pad();

        SDL_GameController* pad = nullptr;
        int seenDevices = 0;

        mutable std::mutex mutex;
        PadState shared;
        Rumble wanted;
        std::atomic<bool> started = false, stopping = false;
        std::string error;
        std::thread thread;
    };
}
