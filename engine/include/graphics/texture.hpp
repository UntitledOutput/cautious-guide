#pragma once

#include "core/util.hpp"

namespace graphics {

    class RenderMgr;

    class GpuTexture {
        class_def(GpuTexture, u32 _handle)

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
