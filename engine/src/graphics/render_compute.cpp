#include "core/profiler.hpp"
#include "graphics/gl_internal.hpp"
#include "graphics/render.hpp"

#include <glad/glad.h>

#include <algorithm>
#include <cstring>
#include <format>
#include <stdexcept>
#include <string>
#include <string_view>

using namespace graphics;
using namespace graphics::gl;

ComputeShaderHandle RenderMgr::create_compute_shader(const ComputeShaderDescriptor& descriptor)
{
    GpuShader shader(make_compute_shader(descriptor));
    shader.layout = reflect(shader.handle, "Params", params_binding);
    if (shader.layout.blockSize > materialStride)
        throw std::runtime_error("compute Params block is bigger than the material stride");

    GLint size[3];
    glGetProgramiv(shader.handle, GL_COMPUTE_WORK_GROUP_SIZE, size);
    for (int i = 0; i < 3; ++i)
        shader.layout.localSize[i] = u32(size[i]);

    compute_shaders.push_back(std::move(shader));
    return ComputeShaderHandle(compute_shaders.size() - 1);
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
        if (slot >= first_user_ssbo_binding && !bound(ComputeBinding::Kind::Buffer, slot))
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
    if (n > computeParamsCap)
    {
        if (computeParamsBuffer)
            glDeleteBuffers(1, &computeParamsBuffer);
        computeParamsCap = grow_cap(std::max(computeParamsCap, 64u), n);
        computeParamsBuffer = make_buffer(GLsizeiptr(computeParamsCap) * materialStride);
    }

    computeParamsStaging.assign(size_t(n) * materialStride, 0);
    for (u32 i = 0; i < n; ++i)
    {
        const auto& p = dispatches[i].params;
        if (!p.empty())
            std::memcpy(computeParamsStaging.data() + size_t(i) * materialStride, p.data(), p.size());
    }
    upload(computeParamsBuffer, 0, GLsizeiptr(computeParamsStaging.size()), computeParamsStaging.data());

    u32 curProgram = 0;
    for (u32 i = 0; i < n; ++i)
    {
        const ComputeDispatch& d = dispatches[i];
        if (d.groups.x == 0 || d.groups.y == 0 || d.groups.z == 0)
            continue;

        const u32 program = compute_shaders[d.shader].handle;
        if (program != curProgram)
        {
            glUseProgram(program);
            curProgram = program;
        }

        if (!d.params.empty())
            glBindBufferRange(GL_UNIFORM_BUFFER, params_binding, computeParamsBuffer, GLintptr(i) * materialStride,
                              GLsizeiptr(d.params.size()));

        for (const ComputeBinding& b : d.bindings)
        {
            if (b.kind == ComputeBinding::Kind::Buffer)
            {
                glBindBufferBase(GL_SHADER_STORAGE_BUFFER, b.slot, buffers[b.resource].handle);
            }
            else
            {
                const GLenum access = b.access == Access::Read    ? GL_READ_ONLY
                                      : b.access == Access::Write ? GL_WRITE_ONLY
                                                                  : GL_READ_WRITE;
                const GpuTexture& t = textures[b.resource];
                glBindImageTexture(b.slot, t.handle, 0, GL_FALSE, 0, access, t.format);
            }
        }

        glDispatchCompute(d.groups.x, d.groups.y, d.groups.z);

        glMemoryBarrier(GL_ALL_BARRIER_BITS);
    }

    glUseProgram(0);
    dispatches.clear();
}

bool RenderMgr::reload_compute_shader(ComputeShaderHandle h, const ComputeShaderDescriptor& descriptor,
                                      std::string* error)
{
    GpuShader fresh(0);
    try
    {
        fresh = GpuShader(make_compute_shader(descriptor));
        fresh.layout = reflect(fresh.handle, "Params", params_binding);
        if (fresh.layout.blockSize > materialStride)
            throw std::runtime_error("compute Params block is bigger than the material stride");
    }
    catch (const std::exception& e)
    {
        if (error)
            *error = e.what();
        return false;
    }

    GLint size[3];
    glGetProgramiv(fresh.handle, GL_COMPUTE_WORK_GROUP_SIZE, size);
    for (int i = 0; i < 3; ++i)
        fresh.layout.localSize[i] = u32(size[i]);

    compute_shaders[h] = std::move(fresh);
    return true;
}
