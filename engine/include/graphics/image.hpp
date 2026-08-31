#pragma once
#include "core/types.hpp"

#include <span>
#include <vector>

namespace graphics
{
    struct DecodedImage
    {
        u32 width = 0, height = 0;
        std::vector<byte> rgba;
    };

    bool decode_image(std::span<const byte> data, DecodedImage& out);
}
