#pragma once

#include "core/types.hpp"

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
        Depth32FStencil8
    };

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
            case PixelFormat::Depth32FStencil8:
                return 8;
            case PixelFormat::RGBA32F:
                return 16;
            case PixelFormat::None:
                return 0;
        }
        return 0;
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
        return f == PixelFormat::RGB8Srgb || f == PixelFormat::RGBA8Srgb || f == PixelFormat::BGRA8Srgb;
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
            default:
                return f;
        }
    }
}
