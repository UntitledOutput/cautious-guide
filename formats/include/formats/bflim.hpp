#pragma once
#include "core/types.hpp"

#include <span>
#include <vector>

namespace bflim
{
    struct Image
    {
        u32 width = 0, height = 0;
        bool srgb = false;
        std::vector<byte> rgba;
    };

    bool decode(std::span<const byte> file, Image& out);
}