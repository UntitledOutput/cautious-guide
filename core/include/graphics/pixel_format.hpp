#pragma once

#include "core/types.hpp"

#include <cstddef>

namespace graphics
{
    enum class PixelFormat : u8
    {
        None,
        R8,
        RG8,
        RGB8,
        RGB8Srgb,
        RGBA8,
        RGBA8Srgb,
        BGRA8,
        BGRA8Srgb,
        RGBA16F,
        RGBA32F,
        R32Uint,
        Depth32F,
        Depth24Stencil8,
        Depth32FStencil8,
        BC1,
        BC1Srgb,
        BC2,
        BC2Srgb,
        BC3,
        BC3Srgb,
        BC4,
        BC5,
        RG32F
    };

    constexpr u32 default_swizzle = 0x00010203;

    constexpr u32 block_size(PixelFormat f)
    {
        switch (f)
        {
            case PixelFormat::BC1:
            case PixelFormat::BC1Srgb:
            case PixelFormat::BC4:
                return 8;
            case PixelFormat::BC2:
            case PixelFormat::BC2Srgb:
            case PixelFormat::BC3:
            case PixelFormat::BC3Srgb:
            case PixelFormat::BC5:
                return 16;
            default:
                return 0;
        }
    }

    constexpr bool is_compressed(PixelFormat f) { return block_size(f) != 0; }

    constexpr u32 pixel_size(PixelFormat f)
    {
        switch (f)
        {
            case PixelFormat::R8:
                return 1;
            case PixelFormat::RG8:
                return 2;
            case PixelFormat::RGB8:
            case PixelFormat::RGB8Srgb:
                return 3;
            case PixelFormat::RGBA8:
            case PixelFormat::RGBA8Srgb:
            case PixelFormat::BGRA8:
            case PixelFormat::BGRA8Srgb:
            case PixelFormat::R32Uint:
            case PixelFormat::Depth32F:
            case PixelFormat::Depth24Stencil8:
                return 4;
            case PixelFormat::RGBA16F:
            case PixelFormat::RG32F:
            case PixelFormat::Depth32FStencil8:
                return 8;
            case PixelFormat::RGBA32F:
                return 16;
            case PixelFormat::None:
                return 0;
            default:
                return 0;
        }
        return 0;
    }

    constexpr std::size_t image_size(PixelFormat f, u32 width, u32 height)
    {
        if (is_compressed(f))
            return std::size_t((width + 3) / 4) * ((height + 3) / 4) * block_size(f);
        return std::size_t(width) * height * pixel_size(f);
    }

    constexpr bool is_depth_format(PixelFormat f)
    {
        return f == PixelFormat::Depth32F || f == PixelFormat::Depth24Stencil8 || f == PixelFormat::Depth32FStencil8;
    }

    constexpr bool has_stencil(PixelFormat f)
    {
        return f == PixelFormat::Depth24Stencil8 || f == PixelFormat::Depth32FStencil8;
    }

    constexpr bool is_srgb(PixelFormat f)
    {
        return f == PixelFormat::RGB8Srgb || f == PixelFormat::RGBA8Srgb || f == PixelFormat::BGRA8Srgb ||
               f == PixelFormat::BC1Srgb || f == PixelFormat::BC2Srgb || f == PixelFormat::BC3Srgb;
    }

    constexpr PixelFormat with_srgb(PixelFormat f, bool srgb)
    {
        if (!srgb)
            return f;
        switch (f)
        {
            case PixelFormat::RGB8:
                return PixelFormat::RGB8Srgb;
            case PixelFormat::RGBA8:
                return PixelFormat::RGBA8Srgb;
            case PixelFormat::BGRA8:
                return PixelFormat::BGRA8Srgb;
            case PixelFormat::BC1:
                return PixelFormat::BC1Srgb;
            case PixelFormat::BC2:
                return PixelFormat::BC2Srgb;
            case PixelFormat::BC3:
                return PixelFormat::BC3Srgb;
            default:
                return f;
        }
    }
}
