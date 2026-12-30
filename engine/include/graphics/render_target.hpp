#pragma once

#include "core/types.hpp"
#include "graphics/pixel_format.hpp"
#include "math/vector.hpp"

#include <cstdint>
#include <vector>

namespace graphics
{
    class RenderMgr;

    using RenderTargetHandle = u32;

    struct RenderTargetDescriptor
    {
        int width;
        int height;
        std::vector<PixelFormat> colorFormats;
        PixelFormat depthFormat = PixelFormat::None;
        math::vec4 clearColor{};
        bool shaderImages = false; // compute shaders read it as an image
    };

    class GpuRenderTarget
    {
    public:
        GpuRenderTarget() = default;
        ~GpuRenderTarget() = default;
        GpuRenderTarget(const GpuRenderTarget&) = delete;
        GpuRenderTarget& operator=(const GpuRenderTarget&) = delete;

        GpuRenderTarget(GpuRenderTarget&& o) noexcept = default;
        GpuRenderTarget& operator=(GpuRenderTarget&& o) noexcept = default;

    private:
        friend RenderMgr;
        bool alive = false;
        int width = 0, height = 0;
        std::vector<u32> colors;
        u32 depth = UINT32_MAX;
        math::vec4 clearColor{};
    };
}
