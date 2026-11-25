#include "graphics/gl_internal.hpp"
#include "graphics/render.hpp"

#include <glad/glad.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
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
    const u32 index = u32(materials.size());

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

    if (pool.vertexCt + vtxCount > pool.vertexCap)
    {
        const u32 cap = grow_cap(pool.vertexCap, pool.vertexCt + vtxCount);
        pool.vbo = grow_buffer(pool.vbo, int(pool.vertexCt) * sizeof(Vertex), GLsizeiptr(cap) * sizeof(Vertex));
        pool.vertexCap = cap;

        glBindVertexArray(pool.vao);
        glBindVertexBuffer(0, pool.vbo, 0, sizeof(Vertex));
        glBindVertexArray(0);
    }

    if (pool.indexCt + idxCount > pool.indexCap)
    {
        const u32 cap = grow_cap(pool.indexCap, pool.indexCt + idxCount);
        pool.ibo = grow_buffer(pool.ibo, GLsizeiptr(pool.indexCt) * sizeof(u32), GLsizeiptr(cap) * sizeof(u32));
        pool.indexCap = cap;

        glBindVertexArray(pool.vao);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, pool.ibo);
        glBindVertexArray(0);
    }

    upload(pool.vbo, GLintptr(pool.vertexCt) * sizeof(Vertex), GLsizeiptr(descriptor.vertices.size_bytes()),
           descriptor.vertices.data());
    upload(pool.ibo, GLintptr(pool.indexCt) * sizeof(u32), GLsizeiptr(descriptor.indices.size_bytes()),
           descriptor.indices.data());

    math::vec3 bmin = descriptor.vertices[0].position;
    math::vec3 bmax = bmin;
    for (const Vertex& v : descriptor.vertices)
        for (int k = 0; k < 3; ++k)
        {
            bmin[k] = std::min(bmin[k], v.position[k]);
            bmax[k] = std::max(bmax[k], v.position[k]);
        }

    meshes.push_back({descriptor.format, pool.vertexCt, pool.indexCt, idxCount, bmin, bmax});

    pool.vertexCt += vtxCount;
    pool.indexCt += idxCount;

    return MeshHandle(meshes.size() - 1);
}

TextureHandle RenderMgr::create_texture(const TextureDescriptor& descriptor)
{
    GLenum internal = 0;
    GpuTexture tex(make_texture(descriptor, internal));
    tex.format = internal;
    textures.push_back(std::move(tex));
    return TextureHandle(textures.size() - 1);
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

        textures.push_back(std::move(tex));
        target.colors.push_back(TextureHandle(textures.size() - 1));
    }

    if (descriptor.depthFormat)
    {
        GpuTexture tex(make_attachment(descriptor.width, descriptor.height, descriptor.depthFormat));
        tex.format = descriptor.depthFormat;
        const bool stencil =
            descriptor.depthFormat == GL_DEPTH24_STENCIL8 || descriptor.depthFormat == GL_DEPTH32F_STENCIL8;
        glFramebufferTexture2D(GL_FRAMEBUFFER, stencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT,
                               GL_TEXTURE_2D, tex.handle, 0);

        textures.push_back(std::move(tex));
        target.depth = TextureHandle(textures.size() - 1);
    }

    if (drawBuffers.empty())
        glDrawBuffer(GL_NONE);
    else
        glDrawBuffers(GLsizei(drawBuffers.size()), drawBuffers.data());

    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE)
        throw std::runtime_error(std::format("render target is incomplete (0x{:x})", status));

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
        if (m.shader != h)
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
    textures.push_back(std::move(t));
    return TextureHandle(textures.size() - 1);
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
    textures.push_back(std::move(t));
    return TextureHandle(textures.size() - 1);
}

void RenderMgr::set_global_texture(std::string_view sampler, TextureHandle texture)
{
    globalTextures[std::string(sampler)] = texture;
    for (auto& m : materials)
    {
        const auto& samplers = shaders[m.shader].layout.samplers;
        if (auto it = samplers.find(std::string(sampler)); it != samplers.end())
            m.textures[it->second] = texture;
    }
}
