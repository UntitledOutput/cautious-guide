#pragma once

struct ImDrawData;

namespace graphics::mtl
{
    bool imgui_init(void* device);
    void imgui_shutdown();
    void imgui_frame(void* renderPassDescriptor);
    void imgui_draw(ImDrawData* drawData, void* commandBuffer, void* encoder);
}
