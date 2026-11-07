#pragma once

#include "graphics/render.hpp"

#include <cstddef>
#include <cstdint>
#include <future>
#include <shaderc/shader_program.hpp>
#include <string>

struct graphics::RenderMgr::ShaderBuild
{
    ShaderDescriptor descriptor;
    shaderc::Program program;
    std::string error;
    std::future<bool> read;
    bool found = false;
    bool begun = false;
    std::string key;
};

namespace graphics::detail
{
    constexpr u32 initial_vertex_cap = 1 << 16;
    constexpr u32 initial_index_cap = 1 << 18;

    struct AttribInfo
    {
        VertexFormat flag;
        rhi::VertexAttribFormat format;
        u32 offset;
    };

    constexpr AttribInfo attribs[] = {
        {VertexFormat::Position, rhi::VertexAttribFormat::Float3, offsetof(Vertex, position)},
        {VertexFormat::Normal, rhi::VertexAttribFormat::Float3, offsetof(Vertex, normal)},
        {VertexFormat::UV0, rhi::VertexAttribFormat::Float2, offsetof(Vertex, uv0)},
        {VertexFormat::Joints, rhi::VertexAttribFormat::UShort4, offsetof(Vertex, joints)},
        {VertexFormat::Weights, rhi::VertexAttribFormat::Float4, offsetof(Vertex, weights)},
        {VertexFormat::UV1, rhi::VertexAttribFormat::Float2, offsetof(Vertex, uv1)},
        {VertexFormat::UV2, rhi::VertexAttribFormat::Float2, offsetof(Vertex, uv2)},
        {VertexFormat::UV3, rhi::VertexAttribFormat::Float2, offsetof(Vertex, uv3)},
        {VertexFormat::Color, rhi::VertexAttribFormat::UByte4Norm, offsetof(Vertex, color)},
        {VertexFormat::Tangent, rhi::VertexAttribFormat::UByte4Norm, offsetof(Vertex, tangent)}};

    inline std::uint64_t align_up(std::uint64_t v, std::uint64_t a) { return a ? (v + a - 1) / a * a : v; }

    inline u32 grow_cap(u32 cap, u32 needed)
    {
        while (cap < needed)
            cap *= 2;
        return cap;
    }

    rhi::VertexLayout mesh_layout(VertexFormat fmt);
    rhi::VertexLayout ui_layout();

    inline rhi::SamplerDesc texture_sampler(bool mips)
    {
        return {rhi::Filter::Linear, rhi::Filter::Linear, mips ? rhi::MipFilter::Linear : rhi::MipFilter::None,
                rhi::Wrap::Repeat,   rhi::Wrap::Repeat,   rhi::Wrap::Repeat};
    }

    inline rhi::SamplerDesc attachment_sampler()
    {
        return {rhi::Filter::Nearest, rhi::Filter::Nearest, rhi::MipFilter::None,
                rhi::Wrap::Clamp,     rhi::Wrap::Clamp,     rhi::Wrap::Clamp};
    }

    inline rhi::SamplerDesc linear_clamp_sampler(bool mips)
    {
        return {rhi::Filter::Linear, rhi::Filter::Linear, mips ? rhi::MipFilter::Linear : rhi::MipFilter::None,
                rhi::Wrap::Clamp,    rhi::Wrap::Clamp,    rhi::Wrap::Clamp};
    }
}
