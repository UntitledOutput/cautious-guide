#pragma once

#include <core/types.hpp>

struct NetworkPacket {

    NetworkPacket(u8 id) : id {id  } {}

    // header
    u8 id;

    // data
    u32 size = 0;
    const unsigned char* data = nullptr;
};
