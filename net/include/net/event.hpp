#pragma once
#include <vector>
#include <span>
#include "core/types.hpp"

namespace net
{
    using PeerId = u32;

    enum class EventType {
        None = 0,
        Connected = 1, Disconnected = 2, Received = 3
    };

    struct Event
    {
        EventType type;
        PeerId peer;
        u8 channel = 0;
        std::vector<u8> data;
    };
}
