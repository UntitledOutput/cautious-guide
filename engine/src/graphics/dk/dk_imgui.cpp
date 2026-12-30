#include "debug/ui_style.hpp"
#include "graphics/dk/dk_device.hpp"
#include "imgui_fsh_dksh.h"
#include "imgui_vsh_dksh.h"

#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <cstring>

namespace graphics::dk
{
    void Deko3dDevice::imgui_new_frame()
    {
        if (imguiShader)
            return;

        ImGuiIO& io = ImGui::GetIO();
        io.BackendRendererName = "deko3d";
        io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures;
        const std::span<const byte> stages[2] = {
            {reinterpret_cast<const byte*>(imgui_vsh_dksh), size_t(imgui_vsh_dksh_size)},
            {reinterpret_cast<const byte*>(imgui_fsh_dksh), size_t(imgui_fsh_dksh_size)},
        };
        imguiShader = load_shader(stages, false);
    }

    void Deko3dDevice::imgui_update_texture(ImTextureData& t)
    {
        auto* id = static_cast<rhi::TextureId*>(t.BackendUserData);
        if (t.Status == ImTextureStatus_WantDestroy)
        {
            if (t.UnusedFrames == 0)
                return;
            if (id)
                destroy(*id);
            delete id;
            t.BackendUserData = nullptr;
            t.SetTexID(ImTextureID_Invalid);
            t.SetStatus(ImTextureStatus_Destroyed);
            return;
        }
        if (t.Status != ImTextureStatus_WantCreate && t.Status != ImTextureStatus_WantUpdates)
            return;

        ImTextureRect area = t.UpdateRect;
        if (t.Status == ImTextureStatus_WantCreate)
        {
            id = new rhi::TextureId(create_texture(
                {.format = PixelFormat::RGBA8, .width = u32(t.Width), .height = u32(t.Height), .label = "imgui"}));
            t.BackendUserData = id;
            t.SetTexID(ImTextureID(imgui_texture(*id)));
            area = {0, 0, u16(t.Width), u16(t.Height)};
        }

        // only send the part that changed
        const Allocation from = staging(u64(area.w) * area.h * 4);
        for (u32 row = 0; row < area.h; ++row)
        {
            byte* line = from.cpu + size_t(row) * area.w * 4;
            const auto* pixels = static_cast<const byte*>(t.GetPixelsAt(area.x, area.y + int(row)));
            if (t.Format == ImTextureFormat_RGBA32)
                std::memcpy(line, pixels, size_t(area.w) * 4);
            else
                for (u32 x = 0; x < area.w; ++x)
                {
                    const byte pixel[4] = {255, 255, 255, pixels[x]};
                    std::memcpy(line + x * 4, pixel, 4);
                }
        }
        cmd.upload(textures.at(*id), {.x = area.x, .y = area.y, .width = area.w, .height = area.h}, from.gpu);
        t.SetStatus(ImTextureStatus_OK);
    }

    void Deko3dDevice::imgui_draw(ImDrawData& data)
    {
        const int width = int(data.DisplaySize.x * data.FramebufferScale.x);
        const int height = int(data.DisplaySize.y * data.FramebufferScale.y);
        if (width <= 0 || height <= 0 || data.TotalIdxCount == 0)
            return;

        // everything goes into one vertex and one index buffer
        const auto vertices =
            allocate_transient(u64(data.TotalVtxCount) * sizeof(ImDrawVert), rhi::BufferUsage::Vertex);
        const auto indices = allocate_transient(u64(data.TotalIdxCount) * sizeof(ImDrawIdx), rhi::BufferUsage::Vertex);
        const auto screen = allocate_transient(16, rhi::BufferUsage::Uniform);
        auto* vertex = reinterpret_cast<byte*>(vertices.cpu);
        auto* index = reinterpret_cast<byte*>(indices.cpu);
        for (const ImDrawList* l : data.CmdLists)
        {
            std::memcpy(vertex, l->VtxBuffer.Data, size_t(l->VtxBuffer.size_in_bytes()));
            std::memcpy(index, l->IdxBuffer.Data, size_t(l->IdxBuffer.size_in_bytes()));
            vertex += l->VtxBuffer.size_in_bytes();
            index += l->IdxBuffer.size_in_bytes();
        }
        const float place[4] = {2.0f / data.DisplaySize.x, -2.0f / data.DisplaySize.y,
                                -1.0f - data.DisplayPos.x * 2.0f / data.DisplaySize.x,
                                1.0f + data.DisplayPos.y * 2.0f / data.DisplaySize.y};
        std::memcpy(screen.cpu, place, sizeof(place));

        const auto setup = [&]
        {
            const DkShader* stages[2] = {&imguiShader->stages[0], &imguiShader->stages[1]};
            dkCmdBufBindShaders(list, DkStageFlag_GraphicsMask, stages, 2);

            DkRasterizerState raster;
            dkRasterizerStateDefaults(&raster);
            raster.cullMode = DkFace_None;
            dkCmdBufBindRasterizerState(list, &raster);
            DkColorState color;
            dkColorStateDefaults(&color);
            color.blendEnableMask = 1;
            dkCmdBufBindColorState(list, &color);
            DkColorWriteState writes;
            dkColorWriteStateDefaults(&writes);
            dkCmdBufBindColorWriteState(list, &writes);
            DkBlendState blend;
            dkBlendStateDefaults(&blend);
            dkBlendStateSetFactors(&blend, DkBlendFactor_SrcAlpha, DkBlendFactor_InvSrcAlpha, DkBlendFactor_One,
                                   DkBlendFactor_InvSrcAlpha);
            dkCmdBufBindBlendStates(list, 0, &blend, 1);
            DkDepthStencilState depth;
            dkDepthStencilStateDefaults(&depth);
            depth.depthTestEnable = depth.depthWriteEnable = false;
            dkCmdBufBindDepthStencilState(list, &depth);

            DkVtxAttribState attributes[3]{};
            attributes[0].offset = offsetof(ImDrawVert, pos);
            attributes[1].offset = offsetof(ImDrawVert, uv);
            attributes[2].offset = offsetof(ImDrawVert, col);
            attributes[0].size = attributes[1].size = DkVtxAttribSize_2x32;
            attributes[0].type = attributes[1].type = DkVtxAttribType_Float;
            attributes[2].size = DkVtxAttribSize_4x8;
            attributes[2].type = DkVtxAttribType_Unorm;
            dkCmdBufBindVtxAttribState(list, attributes, 3);
            const DkVtxBufferState layout{sizeof(ImDrawVert), 0};
            dkCmdBufBindVtxBufferState(list, &layout, 1);
            const DkBufExtents source{buffers.at(vertices.buffer).memory.gpu + vertices.offset,
                                      u32(data.TotalVtxCount * sizeof(ImDrawVert))};
            dkCmdBufBindVtxBuffers(list, 0, &source, 1);
            dkCmdBufBindIdxBuffer(list, sizeof(ImDrawIdx) == 2 ? DkIdxFormat_Uint16 : DkIdxFormat_Uint32,
                                  buffers.at(indices.buffer).memory.gpu + indices.offset);
            const DkBufExtents uniforms{buffers.at(screen.buffer).memory.gpu + screen.offset, 256};
            dkCmdBufBindUniformBuffers(list, DkStage_Vertex, 0, &uniforms, 1);
            cmd.set_viewport(0, 0, width, height);
        };
        setup();

        u32 firstVertex = 0, firstIndex = 0;
        ImTextureID bound = ImTextureID_Invalid;
        for (const ImDrawList* l : data.CmdLists)
        {
            for (const ImDrawCmd& c : l->CmdBuffer)
            {
                if (c.UserCallback)
                {
                    if (c.UserCallback != ImDrawCallback_ResetRenderState)
                        c.UserCallback(l, &c);
                    setup();
                    bound = ImTextureID_Invalid;
                    continue;
                }

                const float left = (c.ClipRect.x - data.DisplayPos.x) * data.FramebufferScale.x;
                const float top = (c.ClipRect.y - data.DisplayPos.y) * data.FramebufferScale.y;
                const float right = (c.ClipRect.z - data.DisplayPos.x) * data.FramebufferScale.x;
                const float bottom = (c.ClipRect.w - data.DisplayPos.y) * data.FramebufferScale.y;
                if (right <= left || bottom <= top)
                    continue;
                cmd.set_scissor(true, int(left), int(float(height) - bottom), int(right - left), int(bottom - top));

                if (const ImTextureID wanted = c.GetTexID(); wanted != bound || bound == ImTextureID_Invalid)
                {
                    bound = wanted;
                    const u32 image = wanted ? u32(wanted) - 1 : empty_image(rhi::TextureType::Tex2D);
                    const DkResHandle handle = dkMakeTextureHandle(image, 0);
                    dkCmdBufBindTextures(list, DkStage_Fragment, 0, &handle, 1);
                }
                dkCmdBufDrawIndexed(list, DkPrimitive_Triangles, c.ElemCount, 1, firstIndex + c.IdxOffset,
                                    i32(firstVertex + c.VtxOffset), 0);
            }
            firstVertex += u32(l->VtxBuffer.Size);
            firstIndex += u32(l->IdxBuffer.Size);
        }
    }

    void Deko3dDevice::imgui_render(rhi::TextureId target)
    {
        ImGui::Render();
        ImDrawData& data = *ImGui::GetDrawData();
        if (data.Textures)
            for (ImTextureData* t : *data.Textures)
                if (t->Status != ImTextureStatus_OK)
                    imgui_update_texture(*t);

        rhi::RenderPassDesc pass;
        pass.colorCount = 1;
        pass.colors[0].texture = target;
        pass.colors[0].load = rhi::LoadOp::Load;
        cmd.begin_render_pass(pass);
        if (const GpuTexture* t = textures.get(target); t && (t->swapchain || is_srgb(t->format)))
            debug::linearize_ui(data);
        imgui_draw(data);
        cmd.end_render_pass();
        cmd.forget_bound_state();
    }

    std::uint64_t Deko3dDevice::imgui_texture(rhi::TextureId id)
    {
        const GpuTexture* t = textures.get(id);
        return t && t->type == rhi::TextureType::Tex2D && t->descriptor != no_descriptor ? t->descriptor + 1 : 0;
    }
}
