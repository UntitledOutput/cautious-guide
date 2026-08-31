#pragma once

#include "core/types.hpp"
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
        std::vector<u32> colorFormats;
        u32 depthFormat = 0;
        math::vec4 clearColor{};
    };

    class GpuRenderTarget
    {
    public:
        explicit GpuRenderTarget(u32 _fbo);
        ~GpuRenderTarget();
        GpuRenderTarget(const GpuRenderTarget&) = delete;
        GpuRenderTarget& operator=(const GpuRenderTarget&) = delete;

        GpuRenderTarget(GpuRenderTarget&& o) noexcept;
        GpuRenderTarget& operator=(GpuRenderTarget&& o) noexcept;

    private:
        friend RenderMgr;
        u32 fbo;
        int width = 0, height = 0;
        std::vector<u32> colors;
        u32 depth = UINT32_MAX;
        math::vec4 clearColor{};
    };
}
