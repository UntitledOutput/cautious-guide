#include "graphics/mtl/mtl_imgui.hpp"

#import <Metal/Metal.h>

#include <imgui.h>
#include <imgui_impl_metal.h>

namespace graphics::mtl
{
    bool imgui_init(void* device) { return ImGui_ImplMetal_Init((__bridge id<MTLDevice>)device); }

    void imgui_shutdown() { ImGui_ImplMetal_Shutdown(); }

    void imgui_frame(void* renderPassDescriptor)
    {
        ImGui_ImplMetal_NewFrame((__bridge MTLRenderPassDescriptor*)renderPassDescriptor);
    }

    void imgui_draw(ImDrawData* drawData, void* commandBuffer, void* encoder)
    {
        ImGui_ImplMetal_RenderDrawData(drawData, (__bridge id<MTLCommandBuffer>)commandBuffer,
                                       (__bridge id<MTLRenderCommandEncoder>)encoder);
    }
}
