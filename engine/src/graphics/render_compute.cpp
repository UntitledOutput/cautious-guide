#include "core/profiler.hpp"
#include "graphics/render.hpp"
#include "graphics/render_internal.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <stdexcept>
#include <string>
#include <string_view>

using namespace graphics;
using namespace graphics::detail;

namespace
{
    bool builtin_storage(const std::string& name) { return name == "Joints" || name == "Instances"; }
}

ComputeDispatch RenderMgr::make_dispatch(ComputeShaderHandle shader) const
{
    if (shader >= compute_shaders.size())
        throw std::runtime_error("compute shader doesn't exist");

    ComputeDispatch d;
    d.shader = shader;
    d.params.resize(compute_shaders[shader].layout.blockSize);
    return d;
}

DispatchSize RenderMgr::groups_for(ComputeShaderHandle shader, u32 x, u32 y, u32 z) const
{
    const u32* ls = compute_shaders.at(shader).layout.localSize;
    auto div = [](u32 n, u32 d) { return (n + d - 1) / d; };
    return {div(x, ls[0]), div(y, ls[1]), div(z, ls[2])};
}

void RenderMgr::set_dispatch_buffer(ComputeDispatch& d, std::string_view block, BufferHandle buffer, Access access)
{
    if (buffer >= buffers.size())
        throw std::runtime_error("buffer doesn't exist");

    const auto& blocks = compute_shaders.at(d.shader).layout.storageBlocks;
    auto it = blocks.find(std::string(block));
    if (it == blocks.end())
        return;

    d.bindings.push_back({ComputeBinding::Kind::Buffer, it->second, buffer, access});
}

void RenderMgr::set_dispatch_image(ComputeDispatch& d, std::string_view image, TextureHandle texture, Access access)
{
    if (texture >= textures.size())
        throw std::runtime_error("texture doesn't exist");

    const auto& images = compute_shaders.at(d.shader).layout.images;
    auto it = images.find(std::string(image));
    if (it == images.end())
        return;

    d.bindings.push_back({ComputeBinding::Kind::Image, it->second, texture, access});
}

void RenderMgr::submit_dispatch(ComputeDispatch d)
{
    if (d.shader >= compute_shaders.size())
        throw std::runtime_error("compute shader doesn't exist");

    const ShaderLayout& layout = compute_shaders[d.shader].layout;
    if (d.params.size() != layout.blockSize)
        throw std::runtime_error("dispatch params don't match the shader (use make_dispatch)");

    auto bound = [&](ComputeBinding::Kind kind, u32 slot)
    {
        return std::any_of(d.bindings.begin(), d.bindings.end(),
                           [&](const ComputeBinding& b) { return b.kind == kind && b.slot == slot; });
    };
    for (const auto& [name, slot] : layout.storageBlocks)
        if (!builtin_storage(name) && !bound(ComputeBinding::Kind::Buffer, slot))
            throw std::runtime_error(std::format("compute dispatch never bound buffer '{}'", name));
    for (const auto& [name, unit] : layout.images)
        if (!bound(ComputeBinding::Kind::Image, unit))
            throw std::runtime_error(std::format("compute dispatch never bound image '{}'", name));

    if (d.groups.x > maxGroups.x || d.groups.y > maxGroups.y || d.groups.z > maxGroups.z)
        throw std::runtime_error("dispatch has more work groups than the GPU allows");

    dispatches.push_back(std::move(d));
}

void RenderMgr::run_dispatches()
{
    if (dispatches.empty())
        return;

    const u32 n = u32(dispatches.size());
    {
        double invocations = 0.0;
        for (const ComputeDispatch& d : dispatches)
            invocations += double(d.groups.x) * double(d.groups.y) * double(d.groups.z);
        prof::Profiler::get().count("compute_dispatches", double(n));
        prof::Profiler::get().count("compute_groups", invocations);
    }

    rhi::CommandBuffer& cmd = device->commands();
    cmd.begin_compute_pass("dispatches");
    for (u32 i = 0; i < n; ++i)
    {
        const ComputeDispatch& d = dispatches[i];
        if (d.groups.x == 0 || d.groups.y == 0 || d.groups.z == 0)
            continue;
        const GpuShader& shader = compute_shaders[d.shader];
        if (!shader.compute)
            continue;

        cmd.set_compute_pipeline(shader.compute);
        bind_params(shader.layout, d.params);

        rhi::Barrier after = rhi::Barrier::None;
        for (const ComputeBinding& b : d.bindings)
        {
            const bool writes = b.access != Access::Read;
            if (b.kind == ComputeBinding::Kind::Buffer)
            {
                cmd.bind_storage_buffer(b.slot, buffers[b.resource].id, 0, 0);
                if (writes)
                    after = after | rhi::Barrier::StorageBuffer | rhi::Barrier::Vertex | rhi::Barrier::Indirect;
            }
            else
            {
                cmd.bind_storage_image(b.slot, textures[b.resource].id, b.access);
                if (writes)
                    after = after | rhi::Barrier::StorageImage | rhi::Barrier::Sampled;
            }
        }

        cmd.dispatch(d.groups.x, d.groups.y, d.groups.z);
        cmd.barrier(after);
    }
    cmd.end_compute_pass();
    dispatches.clear();
}
