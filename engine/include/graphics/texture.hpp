#pragma once

#include "core/types.hpp"
#include "graphics/pixel_format.hpp"
#include "graphics/rhi/rhi_types.hpp"

namespace graphics
{
    class RenderMgr;

    class GpuTexture
    {
    public:
        GpuTexture() = default;
        ~GpuTexture() = default;
        GpuTexture(const GpuTexture&) = delete;
        GpuTexture& operator=(const GpuTexture&) = delete;

        GpuTexture(GpuTexture&&) noexcept = default;
        GpuTexture& operator=(GpuTexture&&) noexcept = default;

    private:
        friend RenderMgr;
        rhi::TextureId id;
        rhi::SamplerId sampler;
        PixelFormat format = PixelFormat::None;
        rhi::TextureType type = rhi::TextureType::Tex2D;
        int width = 0, height = 0;
        u32 mips = 1;
        int size = 0;
    };
}
