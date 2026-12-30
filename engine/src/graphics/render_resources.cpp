#include "graphics/render.hpp"
#include "graphics/render_internal.hpp"
#include "core/profiler.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <functional>
#include <iterator>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace graphics;
using namespace graphics::detail;

namespace
{
    constexpr int warm_target_size = 4;
}

rhi::VertexLayout graphics::detail::mesh_layout(VertexFormat fmt)
{
    rhi::VertexLayout l;
    l.stride = sizeof(Vertex);
    for (u8 loc = 0; loc < std::size(attribs); ++loc)
    {
        const AttribInfo& a = attribs[loc];
        if ((fmt & a.flag) == a.flag)
            l.attributes.push_back({loc, a.format, a.offset});
    }
    return l;
}

rhi::VertexLayout graphics::detail::ui_layout()
{
    rhi::VertexLayout l;
    l.stride = sizeof(UiVertex);
    l.attributes.push_back({0, rhi::VertexAttribFormat::Float2, u32(offsetof(UiVertex, position))});
    for (u8 t = 0; t < ui_max_textures; ++t)
        l.attributes.push_back(
            {u8(1 + t), rhi::VertexAttribFormat::Float2, u32(offsetof(UiVertex, uv) + sizeof(math::vec2) * t)});
    l.attributes.push_back({u8(1 + ui_max_textures), rhi::VertexAttribFormat::Float4, u32(offsetof(UiVertex, color))});
    return l;
}

bool RenderMgr::PipelineKey::operator==(const PipelineKey& o) const
{
    return shader == o.shader && layout == o.layout && format == o.format && state.blend == o.state.blend &&
           state.depthWrite == o.state.depthWrite && state.cullBack == o.state.cullBack &&
           state.cullFront == o.state.cullFront && state.wireframe == o.state.wireframe &&
           state.decal == o.state.decal && depthTest == o.depthTest && depthDone == o.depthDone && src == o.src &&
           dst == o.dst && op == o.op && colors == o.colors && colorCount == o.colorCount && depth == o.depth &&
           biasConstant == o.biasConstant && biasSlope == o.biasSlope;
}

size_t RenderMgr::PipelineKeyHash::operator()(const PipelineKey& k) const
{
    size_t h = std::hash<u32>{}(k.shader);
    const auto mix = [&](size_t v) { h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2); };
    mix(size_t(k.layout));
    mix(size_t(k.format));
    mix(size_t(k.state.blend) | size_t(k.state.depthWrite) << 1 | size_t(k.state.cullBack) << 2 |
        size_t(k.state.wireframe) << 3 | size_t(k.state.decal) << 4 | size_t(k.depthTest) << 5 |
        size_t(k.state.cullFront) << 6 | size_t(k.depthDone) << 7);
    mix(size_t(k.src) | size_t(k.dst) << 8 | size_t(k.op) << 16);
    for (u8 i = 0; i < k.colorCount; ++i)
        mix(size_t(k.colors[i]));
    mix(size_t(k.colorCount) | size_t(k.depth) << 8);
    mix(std::hash<float>{}(k.biasConstant));
    mix(std::hash<float>{}(k.biasSlope));
    return h;
}

RenderMgr::PipelineKey RenderMgr::key_for(ShaderHandle shader, LayoutKind layout, VertexFormat fmt,
                                          const RenderState& state, bool depthTest) const
{
    PipelineKey k;
    k.shader = shader;
    k.layout = layout;
    k.format = layout == LayoutKind::Mesh ? fmt : VertexFormat::None;
    k.state.blend = state.blend;
    k.state.depthWrite = state.depthWrite;
    k.state.cullBack = state.cullBack;
    k.state.cullFront = state.cullFront;
    k.state.wireframe = state.wireframe;
    k.state.decal = state.decal;
    k.depthTest = depthTest;
    switch (state.additive ? BlendMode::Additive : state.blendMode)
    {
        case BlendMode::Alpha:
            break;
        case BlendMode::Additive:
            k.dst = BlendFactor::One;
            break;
        case BlendMode::Subtract:
            k.dst = BlendFactor::One;
            k.op = BlendOp::ReverseSubtract;
            break;
        case BlendMode::Screen:
            k.src = BlendFactor::InvDstColor;
            k.dst = BlendFactor::One;
            break;
        case BlendMode::Multiply:
            k.src = BlendFactor::Zero;
            k.dst = BlendFactor::SrcColor;
            break;
    }
    k.colors = passFormats.colors;
    k.colorCount = passFormats.colorCount;
    k.depth = passFormats.depth;
    k.biasConstant = passBiasConstant;
    k.biasSlope = passBiasSlope;
    return k;
}

rhi::GraphicsPipelineDesc RenderMgr::pipeline_desc(const PipelineKey& key) const
{
    rhi::GraphicsPipelineDesc d;
    d.shader = shaders[key.shader].id;
    if (key.layout == LayoutKind::Mesh)
        d.vertex = mesh_layout(key.format);
    else if (key.layout == LayoutKind::Ui)
        d.vertex = ui_layout();
    d.raster.cull = key.state.cullFront  ? rhi::CullMode::Front
                    : key.state.cullBack ? rhi::CullMode::Back
                                         : rhi::CullMode::None;
    d.raster.wireframe = key.state.wireframe;
    d.raster.depthBias = key.state.decal || key.biasConstant != 0.0f || key.biasSlope != 0.0f;
    d.raster.depthBiasConstant = key.state.decal ? -4.0f : key.biasConstant;
    d.raster.depthBiasSlope = key.state.decal ? -1.0f : key.biasSlope;
    d.depth.test = key.depthTest && key.depth != PixelFormat::None;
    d.depth.write = key.state.depthWrite && key.depth != PixelFormat::None;
    d.depth.compare = key.depthDone ? rhi::CompareOp::LessEqual : rhi::CompareOp::Less;
    d.blend.enabled = key.state.blend;
    d.blend.src = key.src;
    d.blend.dst = key.dst;
    d.blend.op = key.op;
    d.colorFormats = key.colors;
    d.colorCount = key.colorCount;
    d.depthFormat = key.depth;
    return d;
}

rhi::PipelineId RenderMgr::pipeline(const PipelineKey& key)
{
    if (auto it = pipelines.find(key); it != pipelines.end())
        return it->second;

    rhi::PipelineId id;
    if (shaders[key.shader].id)
        id = device->create_pipeline(pipeline_desc(key));
    pipelines.emplace(key, id);
    return id;
}

void RenderMgr::prepare_draws(std::span<const DrawCall> draws)
{
    prepare_pipelines(draws, postActive ? hdrTarget : backbuffer);
}

void RenderMgr::warm_draw(DrawCall draw)
{
    if (!warms_draws())
        return;
    const bool post = post_.enabled && postComposite != invalid_handle && hdrTarget != invalid_handle;
    const GpuRenderTarget& like = targets[post ? hdrTarget : backbuffer];
    const PixelFormat color = textures[like.colors[0]].format, depth = textures[like.depth].format;
    if (warmTarget != invalid_handle && textures[targets[warmTarget].colors[0]].format != color)
    {
        destroy_render_target(warmTarget);
        warmTarget = invalid_handle;
    }
    if (warmTarget == invalid_handle)
        warmTarget = create_render_target({warm_target_size, warm_target_size, {color}, depth});
    draw.cull = false;
    render_with_material(warmTarget, invalid_handle, [&] { submit_draw_call(draw); }, false, nullptr, true);
    device->wait_idle();
}

void RenderMgr::prepare_pipelines(std::span<const DrawCall> draws, RenderTargetHandle mainTarget)
{
    const PassFormats saved = passFormats;
    std::vector<PipelineKey> keys;
    std::vector<rhi::GraphicsPipelineDesc> descs;
    match_smaller_shaders();
    u32 target = UINT32_MAX, material = UINT32_MAX;
    VertexFormat format = VertexFormat::None;
    for (const DrawCall& dc : draws)
    {
        const VertexFormat fmt = meshes[dc.mesh].fmt;
        const RenderTargetHandle shared = dc.late && postActive ? lateTarget : mainTarget;
        const RenderTargetHandle to = dc.target == invalid_handle ? shared : dc.target;
        if (to == target && dc.material == material && fmt == format)
            continue;
        if (to != target)
        {
            const GpuRenderTarget& t = targets[to];
            passFormats = {};
            passFormats.colorCount = u8(t.colors.size());
            for (size_t c = 0; c < t.colors.size(); ++c)
                passFormats.colors[c] = textures[t.colors[c]].format;
            if (t.depth != invalid_handle)
                passFormats.depth = textures[t.depth].format;
        }
        target = to, material = dc.material, format = fmt;
        const Material& m = materials[dc.material];
        if (m.shader >= shaders.size() || !shaders[m.shader].id)
            continue;
        const SmallerShader* smaller = smaller_shader(m);
        const PipelineKey key =
            key_for(smaller ? smaller->smaller : m.shader, LayoutKind::Mesh, fmt, m.state, !m.state.noDepthTest);
        if (pipelines.contains(key))
            continue;
        pipelines.emplace(key, rhi::PipelineId{});
        keys.push_back(key);
        descs.push_back(pipeline_desc(key));
    }
    passFormats = saved;
    if (keys.empty())
        return;
    prof::Scope scope("pipelines");
    std::vector<rhi::PipelineId> ids(keys.size());
    device->create_pipelines(descs, ids);
    for (size_t i = 0; i < keys.size(); ++i)
        pipelines[keys[i]] = ids[i];
}

void RenderMgr::destroy_pipelines(ShaderHandle h)
{
    for (auto it = pipelines.begin(); it != pipelines.end();)
    {
        if (it->first.shader != h)
        {
            ++it;
            continue;
        }
        if (it->second)
            device->destroy(it->second);
        it = pipelines.erase(it);
    }
}

rhi::SamplerId RenderMgr::sampler(const rhi::SamplerDesc& desc)
{
    for (const auto& [d, id] : samplers)
        if (d == desc)
            return id;
    const rhi::SamplerId id = device->create_sampler(desc);
    samplers.emplace_back(desc, id);
    return id;
}

TextureHandle RenderMgr::make_texture(const rhi::TextureDesc& desc, const rhi::SamplerDesc& samplerDesc)
{
    GpuTexture t;
    t.id = device->create_texture(desc);
    t.sampler = sampler(samplerDesc);
    t.format = desc.format;
    t.type = desc.type;
    t.width = int(desc.width);
    t.height = int(desc.height);
    t.mips = desc.mipLevels;
    return store_texture(std::move(t));
}

void RenderMgr::replace_texture(TextureHandle h, const rhi::TextureDesc& desc, const rhi::SamplerDesc& samplerDesc)
{
    GpuTexture& t = textures[h];
    if (t.id)
        device->destroy(t.id);
    t.id = device->create_texture(desc);
    t.sampler = sampler(samplerDesc);
    t.format = desc.format;
    t.type = desc.type;
    t.width = int(desc.width);
    t.height = int(desc.height);
    t.mips = desc.mipLevels;
}

rhi::SamplerId RenderMgr::named_sampler(const std::string& name)
{
    if (name == "sClamp")
        return sampler(linear_clamp_sampler(false));
    if (name == "sCube")
        return sampler(linear_clamp_sampler(true));
    if (name == "sShadow")
        return sampler(attachment_sampler());
    return sampler(texture_sampler(true));
}

void RenderMgr::bind_texture_index(const ShaderLayout& layout, u32 index, TextureHandle t, rhi::SamplerId override)
{
    const GpuTexture& tex = textures[t];
    rhi::CommandBuffer& cmd = device->commands();
    for (const TextureBinding& b : layout.textureBindings)
    {
        if (b.texture != index)
            continue;
        const rhi::SamplerId s = !b.sampler.empty() ? named_sampler(b.sampler) : override ? override : tex.sampler;
        cmd.bind_texture(b.slot, tex.id, s, b.samplerSlot);
    }
}

void RenderMgr::bind_named_samplers(const ShaderLayout& layout)
{
    for (const auto& [name, slot] : layout.samplerBindings)
        device->commands().bind_sampler(slot, named_sampler(name));
}

void RenderMgr::bind_named_texture(const ShaderLayout& layout, std::string_view name, TextureHandle t)
{
    const auto it = layout.samplers.find(name);
    if (it != layout.samplers.end())
        bind_texture_index(layout, it->second, t, {});
}

void RenderMgr::bind_params(const ShaderLayout& layout, std::span<const byte> params)
{
    if (layout.paramSlot == no_slot || params.empty())
        return;
    const rhi::TransientAlloc a = device->allocate_transient(params.size(), rhi::BufferUsage::Uniform);
    std::memcpy(a.cpu, params.data(), params.size());
    device->commands().bind_uniform_buffer(layout.paramSlot, a.buffer, a.offset, params.size());
}

ShaderLayout RenderMgr::make_layout(const rhi::ShaderReflection& reflection, bool compute) const
{
    ShaderLayout l;
    const auto has_block = [&](std::string_view name)
    {
        return std::any_of(reflection.bindings.begin(), reflection.bindings.end(), [&](const rhi::ShaderBinding& b)
                           { return b.kind == rhi::BindingKind::UniformBuffer && b.name == name; });
    };
    const std::string_view paramBlock = !compute && has_block("Material") ? "Material" : "Params";

    for (const rhi::ShaderBinding& b : reflection.bindings)
    {
        switch (b.kind)
        {
            case rhi::BindingKind::UniformBuffer:
                if (b.name == paramBlock)
                {
                    l.paramSlot = b.slot;
                    l.blockSize = b.size;
                    for (const rhi::ShaderParam& p : b.members)
                        l.params[p.name] = {p.offset, p.size, u32(p.type)};
                }
                else if (b.name == "Camera")
                    l.cameraSlot = b.slot;
                else if (b.name == "Object")
                    l.objectSlot = b.slot;
                else if (b.name == "Scene")
                    l.sceneSlot = b.slot;
                break;
            case rhi::BindingKind::StorageBuffer:
                l.storageBlocks[b.name] = b.slot;
                if (b.name == "Joints")
                    l.jointSlot = b.slot;
                else if (b.name == "Instances")
                    l.instanceSlot = b.slot;
                break;
            case rhi::BindingKind::Texture:
            {
                const auto [it, added] = l.samplers.try_emplace(b.name, u32(l.samplers.size()));
                l.textureBindings.push_back({it->second, b.slot, b.samplerSlot, b.sampler});
                break;
            }
            case rhi::BindingKind::Sampler:
                l.samplerBindings.emplace_back(b.name, b.slot);
                break;
            case rhi::BindingKind::StorageImage:
                l.images[b.name] = b.slot;
                break;
        }
    }
    for (int i = 0; i < 3; ++i)
        l.localSize[i] = reflection.localSize[i];
    return l;
}

MaterialHandle RenderMgr::create_material(const ShaderHandle& handle)
{
    const ShaderLayout& layout = shaders[handle].layout;
    const bool reuse = !freeMaterials.empty();
    const u32 index = reuse ? freeMaterials.back() : u32(materials.size());
    if (reuse)
        freeMaterials.pop_back();

    if (index >= materialCap)
    {
        const u32 cap = materialCap ? materialCap * 2 : 256;
        const rhi::BufferId grown = device->create_buffer(
            {std::uint64_t(cap) * materialStride,
             rhi::BufferUsage::Uniform | rhi::BufferUsage::TransferDst | rhi::BufferUsage::TransferSrc,
             rhi::MemoryHint::GpuOnly, "materials"});
        if (materialBuffer)
        {
            device->commands().copy_buffer(materialBuffer, 0, grown, 0, std::uint64_t(materialCap) * materialStride);
            device->destroy(materialBuffer);
        }
        materialBuffer = grown;
        materialCap = cap;
    }

    Material m{};
    m.shader = handle;
    m.params.resize(layout.blockSize);
    m.textures.resize(layout.samplers.size(), 0);

    for (const auto& [name, unit] : layout.samplers)
        m.textures[unit] = default_texture(name);

    m.gpuOffset = index * materialStride;
    if (reuse)
        materials[index] = std::move(m);
    else
        materials.push_back(std::move(m));

    return MaterialHandle(index);
}

MaterialHandle RenderMgr::clone_material(MaterialHandle src)
{
    const u32 shader = materials[src].shader;
    const MaterialHandle h = create_material(shader);
    const Material& s = materials[src];
    Material& m = materials[h];
    m.state = s.state;
    m.params = s.params;
    m.textures = s.textures;
    m.storage = s.storage;
    m.dirty = true;
    return h;
}

MeshHandle RenderMgr::create_mesh(const MeshDescriptor& descriptor)
{
    if (descriptor.vertices.empty() || descriptor.indices.empty())
        throw std::runtime_error("mesh has no vertices or indices");

    FormatPool& pool = get_pool(descriptor.format);
    rhi::CommandBuffer& cmd = device->commands();

    const u32 vtxCount = u32(descriptor.vertices.size());
    const u32 idxCount = u32(descriptor.indices.size());

    u32 baseVtx = 0, firstIdx = 0;
    const bool vtxReuse = acquire_range(pool.freeVertices, vtxCount, baseVtx);
    const bool idxReuse = acquire_range(pool.freeIndices, idxCount, firstIdx);

    const auto grow = [&](rhi::BufferId& buf, rhi::BufferUsage usage, std::uint64_t used, std::uint64_t bytes)
    {
        const rhi::BufferId grown = device->create_buffer(
            {bytes, usage | rhi::BufferUsage::TransferDst | rhi::BufferUsage::TransferSrc, rhi::MemoryHint::GpuOnly});
        cmd.copy_buffer(buf, 0, grown, 0, used);
        device->destroy(buf);
        buf = grown;
    };

    if (!vtxReuse && pool.vertexCt + vtxCount > pool.vertexCap)
    {
        const u32 cap = grow_cap(pool.vertexCap, pool.vertexCt + vtxCount);
        grow(pool.vbo, rhi::BufferUsage::Vertex, std::uint64_t(pool.vertexCt) * sizeof(Vertex),
             std::uint64_t(cap) * sizeof(Vertex));
        pool.vertexCap = cap;
    }

    if (!idxReuse && pool.indexCt + idxCount > pool.indexCap)
    {
        const u32 cap = grow_cap(pool.indexCap, pool.indexCt + idxCount);
        grow(pool.ibo, rhi::BufferUsage::Index, std::uint64_t(pool.indexCt) * sizeof(u32),
             std::uint64_t(cap) * sizeof(u32));
        pool.indexCap = cap;
    }

    if (!vtxReuse)
    {
        baseVtx = pool.vertexCt;
        pool.vertexCt += vtxCount;
    }
    if (!idxReuse)
    {
        firstIdx = pool.indexCt;
        pool.indexCt += idxCount;
    }

    device->update_buffer(
        pool.vbo, std::uint64_t(baseVtx) * sizeof(Vertex),
        {reinterpret_cast<const byte*>(descriptor.vertices.data()), descriptor.vertices.size_bytes()});
    device->update_buffer(pool.ibo, std::uint64_t(firstIdx) * sizeof(u32),
                          {reinterpret_cast<const byte*>(descriptor.indices.data()), descriptor.indices.size_bytes()});

    math::vec3 bmin = descriptor.vertices[0].position;
    math::vec3 bmax = bmin;
    for (const Vertex& v : descriptor.vertices)
        for (int k = 0; k < 3; ++k)
        {
            bmin[k] = std::min(bmin[k], v.position[k]);
            bmax[k] = std::max(bmax[k], v.position[k]);
        }

    const GpuMesh mesh{descriptor.format, baseVtx, firstIdx, idxCount, bmin, bmax, vtxCount, true};
    if (!freeMeshes.empty())
    {
        const MeshHandle h = freeMeshes.back();
        freeMeshes.pop_back();
        meshes[h] = mesh;
        if (dataCheck)
            remember_mesh(h, descriptor);
        return h;
    }
    meshes.push_back(mesh);
    if (dataCheck)
        remember_mesh(MeshHandle(meshes.size() - 1), descriptor);
    return MeshHandle(meshes.size() - 1);
}

TextureHandle RenderMgr::create_texture(const TextureDescriptor& d)
{
    const PixelFormat format = with_srgb(d.format, d.sRGB);
    if (d.is_storage && is_srgb(format))
        throw std::runtime_error("sRGB formats can't be used as storage images");

    const bool given = !d.levels.empty();
    const bool mips = !d.is_storage && d.generate_mips && !given && !is_compressed(format);
    rhi::TextureDesc desc;
    desc.format = format;
    desc.width = u32(std::max(d.width, 1));
    desc.height = u32(std::max(d.height, 1));
    desc.mipLevels = mips ? 1 + u32(std::floor(std::log2(float(std::max(desc.width, desc.height))))) : 1;
    if (given)
        desc.mipLevels = u32(d.levels.size());
    desc.swizzle = d.swizzle;
    desc.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst | rhi::TextureUsage::TransferSrc;
    if (d.is_storage)
        desc.usage = desc.usage | rhi::TextureUsage::Storage;

    rhi::SamplerDesc filter = texture_sampler(desc.mipLevels > 1);
    filter.u = d.clampU ? rhi::Wrap::Clamp : rhi::Wrap::Repeat;
    filter.v = d.clampV ? rhi::Wrap::Clamp : rhi::Wrap::Repeat;
    const TextureHandle h = make_texture(desc, filter);
    for (u32 level = 0; level < u32(d.levels.size()); ++level)
        device->upload_texture(textures[h].id, 0, level, d.levels[level]);
    if (!given && d.has_data && !d.data.empty())
    {
        device->upload_texture(textures[h].id, 0, 0, d.data);
        if (mips)
            device->commands().generate_mipmaps(textures[h].id);
    }
    return h;
}

void RenderMgr::update_texture(TextureHandle h, std::span<const byte> pixels)
{
    if (!texture_alive(h))
        return;
    const GpuTexture& t = textures[h];
    device->upload_texture(t.id, 0, 0, pixels);
    if (t.mips > 1 && !is_compressed(t.format))
        device->commands().generate_mipmaps(t.id);
}

RenderTargetHandle RenderMgr::create_render_target(const RenderTargetDescriptor& descriptor)
{
    if (descriptor.colorFormats.empty() && descriptor.depthFormat == PixelFormat::None)
        throw std::runtime_error("render target has no attachments");
    if (descriptor.colorFormats.size() > rhi::max_color_attachments)
        throw std::runtime_error("render target has too many color attachments");

    GpuRenderTarget target;
    target.alive = true;
    target.width = descriptor.width;
    target.height = descriptor.height;
    target.clearColor = descriptor.clearColor;

    const rhi::TextureUsage usage = rhi::TextureUsage::RenderTarget | rhi::TextureUsage::Sampled |
                                    rhi::TextureUsage::TransferSrc | rhi::TextureUsage::TransferDst;
    for (PixelFormat f : descriptor.colorFormats)
    {
        rhi::TextureDesc d;
        d.format = f;
        d.width = u32(std::max(descriptor.width, 1));
        d.height = u32(std::max(descriptor.height, 1));
        d.usage = descriptor.shaderImages ? usage | rhi::TextureUsage::Storage : usage;
        target.colors.push_back(make_texture(d, attachment_sampler()));
    }

    if (descriptor.depthFormat != PixelFormat::None)
    {
        rhi::TextureDesc d;
        d.format = descriptor.depthFormat;
        d.width = u32(std::max(descriptor.width, 1));
        d.height = u32(std::max(descriptor.height, 1));
        d.usage = usage;
        target.depth = make_texture(d, attachment_sampler());
    }

    if (!freeTargets.empty())
    {
        const RenderTargetHandle h = freeTargets.back();
        freeTargets.pop_back();
        targets[h] = std::move(target);
        return h;
    }
    targets.push_back(std::move(target));
    return RenderTargetHandle(targets.size() - 1);
}

namespace
{
    rhi::BufferDesc buffer_desc(const BufferDescriptor& d)
    {
        rhi::BufferUsage usage = rhi::BufferUsage::TransferDst | rhi::BufferUsage::TransferSrc;
        if ((d.usage & BufferUsage::Storage) == BufferUsage::Storage)
            usage = usage | rhi::BufferUsage::Storage;
        if ((d.usage & BufferUsage::Vertex) == BufferUsage::Vertex)
            usage = usage | rhi::BufferUsage::Vertex;
        if ((d.usage & BufferUsage::Index) == BufferUsage::Index)
            usage = usage | rhi::BufferUsage::Index;
        if ((d.usage & BufferUsage::Indirect) == BufferUsage::Indirect)
            usage = usage | rhi::BufferUsage::Indirect;
        const rhi::MemoryHint memory = (d.usage & BufferUsage::Readback) == BufferUsage::Readback
                                           ? rhi::MemoryHint::Readback
                                           : rhi::MemoryHint::GpuOnly;
        return {d.size, usage, memory, nullptr};
    }
}

BufferHandle RenderMgr::create_buffer(const BufferDescriptor& d)
{
    if (d.size == 0)
        throw std::runtime_error("buffer size is 0");
    if (d.initialData.size() > d.size)
        throw std::runtime_error("buffer initial data is bigger than the buffer");

    GpuBuffer b;
    b.id = device->create_buffer(buffer_desc(d), d.initialData);
    b.size = d.size;
    b.usage = d.usage;

    if (!freeBuffers.empty())
    {
        const BufferHandle h = freeBuffers.back();
        freeBuffers.pop_back();
        buffers[h] = b;
        return h;
    }
    buffers.push_back(b);
    return BufferHandle(buffers.size() - 1);
}

void RenderMgr::update_buffer(BufferHandle h, size_t offset, std::span<const byte> data)
{
    if (h >= buffers.size())
        throw std::runtime_error("buffer doesn't exist");
    if (offset + data.size() > buffers[h].size)
        throw std::runtime_error("buffer update out of range");
    device->update_buffer(buffers[h].id, offset, data);
}

void RenderMgr::resize_buffer(BufferHandle h, size_t newSize)
{
    GpuBuffer& b = buffers.at(h);
    if (newSize == b.size)
        return;

    const rhi::BufferId grown = device->create_buffer(buffer_desc({newSize, b.usage, {}}));
    device->commands().copy_buffer(b.id, 0, grown, 0, std::min(b.size, newSize));
    device->destroy(b.id);
    b.id = grown;
    b.size = newSize;
}

void RenderMgr::read_buffer(BufferHandle h, size_t offset, std::span<byte> out)
{
    const GpuBuffer& b = buffers.at(h);
    if (offset + out.size() > b.size)
        throw std::runtime_error("buffer read out of range");
    device->read_buffer(b.id, offset, out);
}

TextureHandle RenderMgr::create_cubemap(int size)
{
    const u32 levels = 1 + u32(std::floor(std::log2(float(std::max(size, 1)))));
    rhi::TextureDesc d;
    d.type = rhi::TextureType::Cube;
    d.format = PixelFormat::RGBA16F;
    d.width = d.height = u32(std::max(size, 1));
    d.mipLevels = levels;
    d.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::RenderTarget | rhi::TextureUsage::TransferDst |
              rhi::TextureUsage::TransferSrc;
    const TextureHandle h = make_texture(d, linear_clamp_sampler(true));
    textures[h].size = size;
    return h;
}

TextureHandle RenderMgr::create_texture_array(int width, int height, std::span<const std::vector<byte>> layers,
                                              PixelFormat format)
{
    rhi::TextureDesc d;
    d.type = rhi::TextureType::Tex2DArray;
    d.format = format;
    d.width = u32(std::max(width, 1));
    d.height = u32(std::max(height, 1));
    d.layers = u32(std::max<size_t>(layers.size(), 1));
    d.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst | rhi::TextureUsage::TransferSrc;
    const TextureHandle h = make_texture(d, linear_clamp_sampler(false));
    for (u32 i = 0; i < layers.size(); ++i)
        device->upload_texture(textures[h].id, i, 0, layers[i]);
    return h;
}

TextureHandle RenderMgr::create_cubemap(int size, std::span<const std::vector<byte>> faceLevels, PixelFormat format)
{
    const u32 levels = u32(faceLevels.size() / 6);
    rhi::TextureDesc d;
    d.type = rhi::TextureType::Cube;
    d.format = format;
    d.width = d.height = u32(std::max(size, 1));
    d.mipLevels = std::max<u32>(levels, 1);
    d.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst | rhi::TextureUsage::TransferSrc;
    const TextureHandle h = make_texture(d, linear_clamp_sampler(true));
    for (u32 level = 0; level < levels; ++level)
        for (u32 f = 0; f < 6; ++f)
            device->upload_texture(textures[h].id, f, level, faceLevels[size_t(level) * 6 + f]);
    textures[h].size = size;
    return h;
}

void RenderMgr::update_cubemap(TextureHandle h, std::span<const std::vector<byte>> faceLevels)
{
    if (!texture_alive(h))
        return;
    for (size_t i = 0; i < faceLevels.size(); ++i)
        device->upload_texture(textures[h].id, u32(i % 6), u32(i / 6), faceLevels[i]);
}

void RenderMgr::set_global_storage(std::string_view block, BufferHandle buffer)
{
    if (buffer == invalid_handle)
        globalStorage.erase(std::string(block));
    else
        globalStorage[std::string(block)] = buffer;
}

void RenderMgr::set_global_texture(std::string_view sampler, TextureHandle texture)
{
    globalTextures[std::string(sampler)] = texture;
    std::vector<u32> units(shaders.size(), no_slot);
    for (size_t i = 0; i < shaders.size(); ++i)
        if (const auto it = shaders[i].layout.samplers.find(sampler); it != shaders[i].layout.samplers.end())
            units[i] = it->second;
    for (auto& m : materials)
        if (m.alive && units[m.shader] != no_slot)
            m.textures[units[m.shader]] = texture;
}

TextureHandle RenderMgr::store_texture(GpuTexture&& texture)
{
    if (!freeTextures.empty())
    {
        const TextureHandle h = freeTextures.back();
        freeTextures.pop_back();
        textures[h] = std::move(texture);
        return h;
    }
    textures.push_back(std::move(texture));
    return TextureHandle(textures.size() - 1);
}

bool RenderMgr::builtin_texture(TextureHandle h) const
{
    return h == whiteTexture || h == blackTexture || h == normalTexture || h == sceneColorTexture || h == sceneDepthTexture ||
           h == blackCube;
}

void RenderMgr::destroy_texture(TextureHandle h)
{
    if (!texture_alive(h) || builtin_texture(h))
        return;

    device->destroy(textures[h].id);
    textures[h] = GpuTexture{};
    freeTextures.push_back(h);

    std::erase_if(globalTextures, [h](const auto& entry) { return entry.second == h; });
    for (Material& m : materials)
    {
        if (!m.alive)
            continue;
        for (const auto& [name, unit] : shaders[m.shader].layout.samplers)
            if (m.textures[unit] == h)
                m.textures[unit] = default_texture(name);
    }
}

void RenderMgr::destroy_render_target(RenderTargetHandle h)
{
    if (h >= targets.size() || !targets[h].alive)
        return;

    GpuRenderTarget& t = targets[h];
    for (TextureHandle c : t.colors)
        destroy_texture(c);
    if (t.depth != invalid_handle)
        destroy_texture(t.depth);
    t = GpuRenderTarget{};
    freeTargets.push_back(h);
}

void RenderMgr::destroy_buffer(BufferHandle h)
{
    if (h >= buffers.size() || !buffers[h].id)
        return;

    device->destroy(buffers[h].id);
    buffers[h] = GpuBuffer{};
    freeBuffers.push_back(h);
}

void RenderMgr::destroy_material(MaterialHandle h)
{
    if (h >= materials.size() || !materials[h].alive || h == shadowMaterial)
        return;

    Material& m = materials[h];
    m.alive = false;
    m.dirty = false;
    m.params.clear();
    m.params.shrink_to_fit();
    m.textures.clear();
    m.textures.shrink_to_fit();
    freeMaterials.push_back(h);
}

void RenderMgr::destroy_mesh(MeshHandle h)
{
    if (h >= meshes.size() || !meshes[h].alive)
        return;

    GpuMesh& m = meshes[h];
    FormatPool& pool = get_pool(m.fmt);
    release_range(pool.freeVertices, pool.vertexCt, m.base_vtx, m.vtxCount);
    release_range(pool.freeIndices, pool.indexCt, m.first_idx, m.idx);
    m.alive = false;
    m.idx = 0;
    m.vtxCount = 0;
    if (dataCheck)
        forget_mesh(h);
    freeMeshes.push_back(h);
}

bool RenderMgr::acquire_range(std::vector<PoolRange>& ranges, u32 count, u32& first)
{
    for (auto it = ranges.begin(); it != ranges.end(); ++it)
    {
        if (it->count < count)
            continue;
        first = it->first;
        it->first += count;
        it->count -= count;
        if (it->count == 0)
            ranges.erase(it);
        return true;
    }
    return false;
}

void RenderMgr::release_range(std::vector<PoolRange>& ranges, u32& end, u32 first, u32 count)
{
    if (count == 0)
        return;

    if (first + count == end)
    {
        end = first;
        while (!ranges.empty() && ranges.back().first + ranges.back().count == end)
        {
            end = ranges.back().first;
            ranges.pop_back();
        }
        return;
    }

    auto it =
        std::lower_bound(ranges.begin(), ranges.end(), first, [](const PoolRange& r, u32 v) { return r.first < v; });
    it = ranges.insert(it, PoolRange{first, count});

    if (auto next = std::next(it); next != ranges.end() && it->first + it->count == next->first)
    {
        it->count += next->count;
        ranges.erase(next);
    }
    if (it != ranges.begin())
    {
        auto prev = std::prev(it);
        if (prev->first + prev->count == it->first)
        {
            prev->count += it->count;
            ranges.erase(it);
        }
    }
}

void RenderMgr::read_texture(TextureHandle h, std::span<byte> out)
{
    if (!texture_alive(h))
        return;
    device->read_texture(textures[h].id, 0, 0, out);
}

void RenderMgr::read_texture(TextureHandle h, u32 slice, u32 mip, std::span<byte> out)
{
    if (!texture_alive(h))
        return;
    device->read_texture(textures[h].id, slice, mip, out);
}
