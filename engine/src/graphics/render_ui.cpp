#include "graphics/render.hpp"
#include "graphics/render_internal.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

using namespace graphics;
using namespace graphics::detail;

namespace
{
    rhi::Wrap ui_wrap(UiWrap w)
    {
        return w == UiWrap::Repeat ? rhi::Wrap::Repeat : w == UiWrap::Mirror ? rhi::Wrap::Mirror : rhi::Wrap::Clamp;
    }

    struct IVec2
    {
        int x, y;
    };

    constexpr RenderState ui_state{.blend = true, .depthWrite = false, .cullBack = false};
}

void RenderMgr::submit_ui_quad(const std::array<UiVertex, 4>& quad, const UiDrawState& state)
{
    UiDrawState next = state;
    next.behindScene = uiBehindScene;
    if (uiBatches.empty() || !(uiBatches.back().state == next))
        uiBatches.push_back({next, u32(uiVertices.size()), 0});
    for (int i : {0, 1, 2, 2, 1, 3})
        uiVertices.push_back(quad[i]);
    uiBatches.back().count += 6;
}

void RenderMgr::render_ui(const FrameData& fd)
{
    if (uiBatches.empty() || uiShader == invalid_handle)
    {
        uiVertices.clear();
        uiBatches.clear();
        return;
    }

    rhi::CommandBuffer& cmd = device->commands();
    const size_t bytes = uiVertices.size() * sizeof(UiVertex);
    const rhi::TransientAlloc vertices = device->allocate_transient(bytes, rhi::BufferUsage::Vertex);
    std::memcpy(vertices.cpu, uiVertices.data(), bytes);

    begin_pass(backbuffer, rhi::LoadOp::Load);
    const GpuShader& shader = shaders[uiShader];
    const ShaderLayout& layout = shader.layout;
    const int vw = backbufferW, vh = backbufferH;
    std::vector<byte> params(layout.blockSize, 0);
    const auto set = [&](std::string_view name, const auto& value)
    {
        const auto it = layout.params.find(name);
        if (it != layout.params.end() && sizeof(value) <= it->second.size)
            std::memcpy(params.data() + it->second.offset, &value, sizeof(value));
    };

    rhi::PipelineId curPipeline;
    TextureHandle backdrop = invalid_handle;
    for (const UiBatch& b : uiBatches)
    {
        const UiDrawState& s = b.state;
        if (backdrop == invalid_handle &&
            std::find(s.textures.begin(), s.textures.begin() + s.textureCount, uiBackdropTexture) !=
                s.textures.begin() + s.textureCount)
        {
            backdrop = capture_ui_backdrop(fd);
            begin_pass(backbuffer, rhi::LoadOp::Load);
            curPipeline = {};
        }
        PipelineKey key = key_for(uiShader, LayoutKind::Ui, VertexFormat::None, ui_state, false);
        key.src = s.src;
        key.dst = s.dst;
        key.op = s.op;
        const rhi::PipelineId pso = pipeline(key);
        if (!pso)
            continue;
        if (pso != curPipeline)
        {
            cmd.set_pipeline(pso);
            if (!curPipeline)
                bind_frame(layout, fd);
            curPipeline = pso;
        }
        cmd.set_vertex_buffer(vertices.buffer, vertices.offset);

        for (int t = 0; t < ui_max_textures; ++t)
        {
            const TextureHandle bound =
                t < s.textureCount && s.textures[t] == uiBackdropTexture && backdrop != invalid_handle ? backdrop
                : t < s.textureCount ? s.textures[t] : invalid_handle;
            const bool valid = bound != invalid_handle && bound < textures.size() && texture_alive(bound);
            const GpuTexture& tex = textures[valid ? bound : whiteTexture];
            rhi::SamplerId samp = tex.sampler;
            if (valid)
            {
                rhi::SamplerDesc d = texture_sampler(tex.mips > 1);
                d.u = ui_wrap(s.wrapS[t]);
                d.v = ui_wrap(s.wrapT[t]);
                samp = sampler(d);
            }
            const auto it = layout.samplers.find("uTexture" + std::to_string(t));
            if (it != layout.samplers.end())
                bind_texture_index(layout, it->second, valid ? bound : whiteTexture, samp);
        }

        const bool masked = s.behindScene && hdrTarget != invalid_handle && postActive;
        if (const auto it = layout.samplers.find("uSceneDepth"); it != layout.samplers.end())
            bind_texture_index(layout, it->second, masked ? targets[hdrTarget].depth : whiteTexture,
                               sampler(attachment_sampler()));

        std::fill(params.begin(), params.end(), byte(0));
        set("uBehindScene", masked ? 1 : 0);
        set("uHalfCanvas", math::vec2{uiCanvas.x * 0.5f, uiCanvas.y * 0.5f});
        set("uBlack", s.black);
        set("uWhite", s.white);
        set("uTextureCount", int(s.textureCount));
        set("uColorCombine", IVec2{int(s.colorCombine[0]), int(s.colorCombine[1])});
        set("uAlphaCombine", IVec2{int(s.alphaCombine[0]), int(s.alphaCombine[1])});
        set("uShade", int(s.shade));
        set("uAlphaTest", math::vec2{float(s.alphaFunc), s.alphaRef});
        set("uIndirect", s.indirect);
        bind_params(layout, params);

        if (s.clipped)
        {
            const float sx = float(vw) / uiCanvas.x, sy = float(vh) / uiCanvas.y;
            const float x0 = (s.clip.x + uiCanvas.x * 0.5f) * sx, x1 = (s.clip.z + uiCanvas.x * 0.5f) * sx;
            const float y0 = (s.clip.y + uiCanvas.y * 0.5f) * sy, y1 = (s.clip.w + uiCanvas.y * 0.5f) * sy;
            cmd.set_scissor(true, int(x0), int(y0), int(std::max(0.0f, x1 - x0)), int(std::max(0.0f, y1 - y0)));
        }
        else
            cmd.set_scissor(false, 0, 0, 0, 0);
        cmd.draw(b.count, 1, b.first);
    }
    cmd.set_scissor(false, 0, 0, 0, 0);
    end_pass();

    uiVertices.clear();
    uiBatches.clear();
}
