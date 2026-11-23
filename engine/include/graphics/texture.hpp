#pragma once

#include "core/types.hpp"

namespace graphics
{
    class RenderMgr;

    class GpuTexture
    {
    public:
        explicit GpuTexture(u32 _handle);
        ~GpuTexture() = default;
        GpuTexture(const GpuTexture&) = delete;
        GpuTexture& operator=(const GpuTexture&) = delete;

        GpuTexture(GpuTexture&&) noexcept = default;
        GpuTexture& operator=(GpuTexture&&) noexcept = default;

    private:
        friend RenderMgr;
        u32 handle;
        u32 format = 0;

        u32 target = 0x0DE1;
        int size = 0;
    };
}
