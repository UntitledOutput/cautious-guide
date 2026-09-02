#include "graphics/gl_internal.hpp"
#include "graphics/render.hpp"

#include <glad/glad.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <iterator>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace graphics;
using namespace graphics::gl;

ShaderHandle RenderMgr::create_shader(const ShaderDescriptor& descriptor)
{
    u32* _shaders = new u32[2];
    _shaders[0] = make_shader(GL_VERTEX_SHADER, descriptor.vertexSource.c_str());
    _shaders[1] = make_shader(GL_FRAGMENT_SHADER, descriptor.fragmentSource.c_str());

    GpuShader shader(make_program(_shaders, 2));
    shader.layout = reflect(shader.handle, "Material", material_binding);
    if (shader.layout.blockSize > materialStride)
        throw std::runtime_error("material block is bigger than the material stride");
    shaders.push_back(std::move(shader));

    return ShaderHandle(shaders.size() - 1);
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
        materialBuffer = materialBuffer
                             ? grow_buffer(materialBuffer, materialCap * materialStride, cap * materialStride)
                             : make_buffer(cap * materialStride);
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
    m.dirty = true;
    return h;
}

MeshHandle RenderMgr::create_mesh(const MeshDescriptor& descriptor)
{
    if (descriptor.vertices.empty() || descriptor.indices.empty())
        throw std::runtime_error("mesh has no vertices or indices");

    FormatPool& pool = get_pool(descriptor.format);

    const u32 vtxCount = u32(descriptor.vertices.size());
    const u32 idxCount = u32(descriptor.indices.size());

    u32 baseVtx = 0, firstIdx = 0;
    const bool vtxReuse = acquire_range(pool.freeVertices, vtxCount, baseVtx);
    const bool idxReuse = acquire_range(pool.freeIndices, idxCount, firstIdx);

    if (!vtxReuse && pool.vertexCt + vtxCount > pool.vertexCap)
    {
        const u32 cap = grow_cap(pool.vertexCap, pool.vertexCt + vtxCount);
        pool.vbo = grow_buffer(pool.vbo, int(pool.vertexCt) * sizeof(Vertex), GLsizeiptr(cap) * sizeof(Vertex));
        pool.vertexCap = cap;

        glBindVertexArray(pool.vao);
        glBindVertexBuffer(0, pool.vbo, 0, sizeof(Vertex));
        glBindVertexArray(0);
    }

    if (!idxReuse && pool.indexCt + idxCount > pool.indexCap)
    {
        const u32 cap = grow_cap(pool.indexCap, pool.indexCt + idxCount);
        pool.ibo = grow_buffer(pool.ibo, GLsizeiptr(pool.indexCt) * sizeof(u32), GLsizeiptr(cap) * sizeof(u32));
        pool.indexCap = cap;

        glBindVertexArray(pool.vao);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, pool.ibo);
        glBindVertexArray(0);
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

    upload(pool.vbo, GLintptr(baseVtx) * sizeof(Vertex), GLsizeiptr(descriptor.vertices.size_bytes()),
           descriptor.vertices.data());
    upload(pool.ibo, GLintptr(firstIdx) * sizeof(u32), GLsizeiptr(descriptor.indices.size_bytes()),
           descriptor.indices.data());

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
        return h;
    }
    meshes.push_back(mesh);
    return MeshHandle(meshes.size() - 1);
}

TextureHandle RenderMgr::create_texture(const TextureDescriptor& descriptor)
{
    GLenum internal = 0;
    GpuTexture tex(make_texture(descriptor, internal));
    tex.format = internal;
    return store_texture(std::move(tex));
}

RenderTargetHandle RenderMgr::create_render_target(const RenderTargetDescriptor& descriptor)
{
    if (descriptor.colorFormats.empty() && !descriptor.depthFormat)
        throw std::runtime_error("render target has no attachments");

    u32 fbo = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);

    GpuRenderTarget target(fbo);
    target.width = descriptor.width;
    target.height = descriptor.height;
    target.clearColor = descriptor.clearColor;

    std::vector<GLenum> drawBuffers;
    for (u32 i = 0; i < descriptor.colorFormats.size(); ++i)
    {
        GpuTexture tex(make_attachment(descriptor.width, descriptor.height, descriptor.colorFormats[i]));
        tex.format = descriptor.colorFormats[i];
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i, GL_TEXTURE_2D, tex.handle, 0);
        drawBuffers.push_back(GL_COLOR_ATTACHMENT0 + i);

        target.colors.push_back(store_texture(std::move(tex)));
    }

    if (descriptor.depthFormat)
    {
        GpuTexture tex(make_attachment(descriptor.width, descriptor.height, descriptor.depthFormat));
        tex.format = descriptor.depthFormat;
        const bool stencil =
            descriptor.depthFormat == GL_DEPTH24_STENCIL8 || descriptor.depthFormat == GL_DEPTH32F_STENCIL8;
        glFramebufferTexture2D(GL_FRAMEBUFFER, stencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT,
                               GL_TEXTURE_2D, tex.handle, 0);

        target.depth = store_texture(std::move(tex));
    }

    if (drawBuffers.empty())
        glDrawBuffer(GL_NONE);
    else
        glDrawBuffers(GLsizei(drawBuffers.size()), drawBuffers.data());

    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE)
        throw std::runtime_error(std::format("render target is incomplete (0x{:x})", status));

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

BufferHandle RenderMgr::create_buffer(const BufferDescriptor& d)
{
    if (d.size == 0)
        throw std::runtime_error("buffer size is 0");
    if (d.initialData.size() > d.size)
        throw std::runtime_error("buffer initial data is bigger than the buffer");

    GpuBuffer b;
    b.handle = make_buffer(GLsizeiptr(d.size));
    b.size = d.size;
    b.usage = d.usage;

    glClearBufferData(GL_COPY_WRITE_BUFFER, GL_R8UI, GL_RED_INTEGER, GL_UNSIGNED_BYTE, nullptr);
    if (!d.initialData.empty())
        upload(b.handle, 0, GLsizeiptr(d.initialData.size()), d.initialData.data());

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
    upload(buffers[h].handle, GLintptr(offset), GLsizeiptr(data.size()), data.data());
}

void RenderMgr::resize_buffer(BufferHandle h, size_t newSize)
{
    GpuBuffer& b = buffers.at(h);
    if (newSize == b.size)
        return;

    const size_t keep = std::min(b.size, newSize);
    b.handle = grow_buffer(b.handle, GLsizeiptr(keep), GLsizeiptr(newSize));
    if (newSize > keep)
        glClearBufferSubData(GL_COPY_WRITE_BUFFER, GL_R8UI, GLintptr(keep), GLsizeiptr(newSize - keep), GL_RED_INTEGER,
                             GL_UNSIGNED_BYTE, nullptr);
    b.size = newSize;
}

void RenderMgr::read_buffer(BufferHandle h, size_t offset, std::span<byte> out)
{
    const GpuBuffer& b = buffers.at(h);
    if (offset + out.size() > b.size)
        throw std::runtime_error("buffer read out of range");

    glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
    glBindBuffer(GL_COPY_READ_BUFFER, b.handle);
    glGetBufferSubData(GL_COPY_READ_BUFFER, GLintptr(offset), GLsizeiptr(out.size()), out.data());
}

bool RenderMgr::reload_shader(ShaderHandle h, const ShaderDescriptor& descriptor, std::string* error)
{
    GpuShader fresh(0);
    try
    {
        u32 stages[2] = {make_shader(GL_VERTEX_SHADER, descriptor.vertexSource.c_str()),
                         make_shader(GL_FRAGMENT_SHADER, descriptor.fragmentSource.c_str())};
        fresh = GpuShader(make_program(stages, 2));
        fresh.layout = reflect(fresh.handle, "Material", material_binding);
        if (fresh.layout.blockSize > materialStride)
            throw std::runtime_error("material block is bigger than the material stride");
    }
    catch (const std::exception& e)
    {
        if (error)
            *error = e.what();
        return false;
    }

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

    shaders[h] = std::move(fresh);
    return true;
}

TextureHandle RenderMgr::create_cubemap(int size)
{
    const int levels = 1 + int(std::floor(std::log2(float(size))));
    u32 tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_CUBE_MAP, tex);
    glTexStorage2D(GL_TEXTURE_CUBE_MAP, levels, GL_RGBA16F, size, size);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    for (GLenum wrap : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R})
        glTexParameteri(GL_TEXTURE_CUBE_MAP, wrap, GL_CLAMP_TO_EDGE);

    GpuTexture t(tex);
    t.format = GL_RGBA16F;
    t.target = GL_TEXTURE_CUBE_MAP;
    t.size = size;
    return store_texture(std::move(t));
}

TextureHandle RenderMgr::create_cubemap(int size, std::span<const std::vector<byte>> faceLevels)
{
    const int levels = int(faceLevels.size() / 6);
    u32 tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_CUBE_MAP, tex);
    glTexStorage2D(GL_TEXTURE_CUBE_MAP, levels, GL_RGBA8, size, size);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (int level = 0; level < levels; ++level)
    {
        const int s = std::max(size >> level, 1);
        for (int f = 0; f < 6; ++f)
            glTexSubImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, level, 0, 0, s, s, GL_RGBA, GL_UNSIGNED_BYTE,
                            faceLevels[size_t(level) * 6 + f].data());
    }
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAX_LEVEL, levels - 1);
    for (GLenum wrap : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R})
        glTexParameteri(GL_TEXTURE_CUBE_MAP, wrap, GL_CLAMP_TO_EDGE);

    GpuTexture t(tex);
    t.format = GL_RGBA8;
    t.target = GL_TEXTURE_CUBE_MAP;
    t.size = size;
    return store_texture(std::move(t));
}

void RenderMgr::set_global_texture(std::string_view sampler, TextureHandle texture)
{
    globalTextures[std::string(sampler)] = texture;
    for (auto& m : materials)
    {
        if (!m.alive)
            continue;
        const auto& samplers = shaders[m.shader].layout.samplers;
        if (auto it = samplers.find(std::string(sampler)); it != samplers.end())
            m.textures[it->second] = texture;
    }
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
    return h == whiteTexture || h == blackTexture || h == normalTexture || h == sceneColorTexture || h == blackCube;
}

void RenderMgr::destroy_texture(TextureHandle h)
{
    if (!texture_alive(h) || builtin_texture(h))
        return;

    glDeleteTextures(1, &textures[h].handle);
    textures[h].handle = 0;
    textures[h].size = 0;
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
    if (h >= targets.size() || targets[h].fbo == 0)
        return;

    GpuRenderTarget& t = targets[h];
    for (TextureHandle c : t.colors)
        destroy_texture(c);
    if (t.depth != invalid_handle)
        destroy_texture(t.depth);
    t = GpuRenderTarget(0);
    freeTargets.push_back(h);
}

void RenderMgr::destroy_buffer(BufferHandle h)
{
    if (h >= buffers.size() || buffers[h].handle == 0)
        return;

    glDeleteBuffers(1, &buffers[h].handle);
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

    auto it = std::lower_bound(ranges.begin(), ranges.end(), first,
                               [](const PoolRange& r, u32 v) { return r.first < v; });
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

void RenderMgr::read_texture(TextureHandle h, u32 format, u32 type, std::span<byte> out)
{
    if (!texture_alive(h))
        return;
    glMemoryBarrier(GL_TEXTURE_UPDATE_BARRIER_BIT | GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glBindTexture(textures[h].target, textures[h].handle);
    glGetTexImage(textures[h].target, 0, format, type, out.data());
}
