#include "core/parallel.hpp"
#include "graphics/render.hpp"
#include "graphics/render_internal.hpp"
#include "graphics/shader_library.hpp"
#include "graphics/shader_watcher.hpp"
#include "io/logger.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <future>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace graphics;

namespace
{
    constexpr u32 shader_read_slots = 16;
}

bool RenderMgr::build_shader(const shaderc::Program& program, bool compute, GpuShader& out, std::string* error)
{
    try
    {
        if (program.compute != compute)
            throw std::runtime_error("[shader] " + program.name +
                                     (compute ? " isn't a compute program" : " is a compute program"));
        rhi::ShaderReflection reflection = shader_reflection(program, device->backend());
        out.id = device->create_shader(shader_desc(program, device->backend()), reflection);
        out.layout = make_layout(reflection, compute);
        out.program = program.name;
        if (out.layout.blockSize > materialStride)
        {
            device->destroy(out.id);
            throw std::runtime_error(compute ? "compute Params block is bigger than the material stride"
                                             : "material block is bigger than the material stride");
        }
        if (compute && out.id)
            out.compute = device->create_pipeline(rhi::ComputePipelineDesc{out.id});
    }
    catch (const std::exception& e)
    {
        if (!error)
            throw;
        *error = e.what();
        return false;
    }
    return true;
}

ShaderHandle RenderMgr::create_shader(const ShaderDescriptor& descriptor)
{
    shaderc::Program program;
    std::string error;
    const bool external = !descriptor.directory.empty();
    if (external ? !shaderc::read_program(descriptor.directory, descriptor.program, program, &error)
                 : !load_shader_program(descriptor.program, program, error))
        throw std::runtime_error("[shader] " + error);
    GpuShader shader;
    if (!build_shader(program, false, shader, &error))
    {
        if (external)
            throw std::runtime_error("[shader] " + descriptor.program + ": " + error);
        LOG(Error) << "[shader] " << descriptor.program << ": " << error;
    }
    shaders.push_back(std::move(shader));
    const ShaderHandle h = ShaderHandle(shaders.size() - 1);
    if (shaderWatcher && !external)
        shaderWatcher->watch(h, false, program);
    return h;
}

u32 RenderMgr::shader_slots() const
{
    return device->primes_shaders() ? device->shader_slots() : std::max(device->shader_slots(), shader_read_slots);
}

u32 RenderMgr::begin_shader(const ShaderDescriptor& descriptor)
{
    auto build = std::make_unique<ShaderBuild>();
    ShaderBuild* b = build.get();
    b->descriptor = descriptor;
    const bool external = !descriptor.directory.empty();
    b->read = std::async(
        external ? std::launch::async : std::launch::deferred,
        [this, b, external]
        {
            if (!external)
                return load_shader_program(b->descriptor.program, b->program, b->error);
            if (!shaderc::read_program(b->descriptor.directory, b->descriptor.program, b->program, &b->error))
                return false;
            if (device->primes_shaders())
                device->prime_shader(shader_desc(b->program, device->backend()));
            return true;
        });
    const u32 id = nextShaderBuild++;
    shaderBuilds.emplace(id, std::move(build));
    return id;
}

bool RenderMgr::shader_ready(u32 id)
{
    ShaderBuild& b = *shaderBuilds.at(id);
    if (b.read.valid())
    {
        if (b.read.wait_for(std::chrono::seconds(0)) == std::future_status::timeout)
            return false;
        b.found = b.read.get();
    }
    if (!b.found || device->primes_shaders())
        return true;
    if (!b.begun)
    {
        const auto begun = std::count_if(shaderBuilds.begin(), shaderBuilds.end(),
                                         [](const auto& entry) { return entry.second->begun; });
        if (u32(begun) >= device->shader_slots())
            return false;
        b.key = device->begin_shader(shader_desc(b.program, device->backend()));
        b.begun = true;
    }
    return device->shader_ready(b.key);
}

ShaderHandle RenderMgr::finish_shader(u32 id)
{
    const std::unique_ptr<ShaderBuild> b = std::move(shaderBuilds.at(id));
    shaderBuilds.erase(id);
    if (b->read.valid())
        b->found = b->read.get();
    std::string error = b->error;
    GpuShader shader;
    if (!b->found || !build_shader(b->program, false, shader, &error))
        throw std::runtime_error("[shader] " + b->descriptor.program + ": " + error);
    shaders.push_back(std::move(shader));
    const ShaderHandle h = ShaderHandle(shaders.size() - 1);
    if (shaderWatcher && b->descriptor.directory.empty())
        shaderWatcher->watch(h, false, b->program);
    return h;
}

void RenderMgr::prime_shaders(std::span<const ShaderDescriptor> descriptors)
{
    if (!device->primes_shaders())
        return;
    core::parallel_for(descriptors.size(),
                       [&](size_t i)
                       {
                           const ShaderDescriptor& d = descriptors[i];
                           shaderc::Program program;
                           std::string error;
                           if (d.directory.empty() || !shaderc::read_program(d.directory, d.program, program, &error))
                               return;
                           device->prime_shader(shader_desc(program, device->backend()));
                       });
}

ComputeShaderHandle RenderMgr::create_compute_shader(const ComputeShaderDescriptor& descriptor)
{
    shaderc::Program program;
    std::string error;
    if (!load_shader_program(descriptor.program, program, error))
        throw std::runtime_error("[shader] " + error);
    GpuShader shader;
    build_shader(program, true, shader, nullptr);
    compute_shaders.push_back(std::move(shader));
    const ComputeShaderHandle h = ComputeShaderHandle(compute_shaders.size() - 1);
    if (shaderWatcher)
        shaderWatcher->watch(h, true, program);
    return h;
}

void RenderMgr::install_shader(ShaderHandle h, GpuShader&& fresh)
{
    const ShaderLayout& old = shaders[h].layout;
    for (Material& m : materials)
    {
        if (!m.alive || m.shader != h)
            continue;

        std::vector<byte> params(fresh.layout.blockSize, 0);
        for (const auto& [name, info] : fresh.layout.params)
            if (auto it = old.params.find(name); it != old.params.end() && it->second.type == info.type)
                std::memcpy(params.data() + info.offset, m.params.data() + it->second.offset, info.size);

        std::vector<u32> textures(fresh.layout.samplers.size(), 0);
        for (const auto& [name, unit] : fresh.layout.samplers)
        {
            auto it = old.samplers.find(name);
            textures[unit] = it != old.samplers.end() ? m.textures[it->second] : default_texture(name);
        }

        m.params = std::move(params);
        m.textures = std::move(textures);
        m.dirty = true;
    }

    destroy_pipelines(h);
    if (shaders[h].id)
        device->destroy(shaders[h].id);
    shaders[h] = std::move(fresh);
}

void RenderMgr::install_compute_shader(ComputeShaderHandle h, GpuShader&& fresh)
{
    GpuShader& old = compute_shaders[h];
    if (old.compute)
        device->destroy(old.compute);
    if (old.id)
        device->destroy(old.id);
    compute_shaders[h] = std::move(fresh);
}

bool RenderMgr::reload_shader(ShaderHandle h, const ShaderDescriptor& descriptor, std::string* error)
{
    shaderc::Program program;
    std::string log;
    GpuShader fresh;
    if (!load_shader_program(descriptor.program, program, log) || !build_shader(program, false, fresh, &log))
    {
        if (error)
            *error = log;
        return false;
    }
    install_shader(h, std::move(fresh));
    if (shaderWatcher)
        shaderWatcher->watch(h, false, program);
    return true;
}

bool RenderMgr::reload_compute_shader(ComputeShaderHandle h, const ComputeShaderDescriptor& descriptor,
                                      std::string* error)
{
    shaderc::Program program;
    std::string log;
    GpuShader fresh;
    if (!load_shader_program(descriptor.program, program, log) || !build_shader(program, true, fresh, &log))
    {
        if (error)
            *error = log;
        return false;
    }
    install_compute_shader(h, std::move(fresh));
    if (shaderWatcher)
        shaderWatcher->watch(h, true, program);
    return true;
}

bool RenderMgr::shader_hot_reload() const { return shaderWatcher != nullptr; }

void RenderMgr::update_shaders(float dt)
{
    if (!shaderWatcher)
        return;
    shaderWatcher->poll(dt,
                        [&](ShaderWatcher::Entry& e)
                        {
                            shaderc::Program fresh;
                            std::string log;
                            GpuShader built;
                            const bool ok = compile_shader_program(e.program, fresh, log) &&
                                            build_shader(fresh, e.compute, built, &log);
                            std::erase_if(shaderErrors,
                                          [&](const ShaderError& s) { return s.program == e.program.name; });
                            if (!ok)
                            {
                                std::fprintf(stderr, "[shader] %s reload failed, keeping the old one:\n%s",
                                             e.program.name.c_str(), log.c_str());
                                shaderErrors.push_back({e.program.name, log});
                                return;
                            }
                            if (e.compute)
                                install_compute_shader(e.handle, std::move(built));
                            else
                                install_shader(e.handle, std::move(built));
                            e.program = fresh;
                            e.files = ShaderWatcher::stamps(fresh);
                            LOG(Info) << string_format("[shader] reloaded %s", fresh.name.c_str());;
                        });
}
