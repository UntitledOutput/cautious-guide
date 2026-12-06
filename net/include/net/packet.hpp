#pragma once

#include <core/types.hpp>

struct NetworkPacket {
    NetworkPacket(u8 id) : id {id  } {}

    u8 id;

    u32 size = 0;
    const unsigned char* data = nullptr;
};
