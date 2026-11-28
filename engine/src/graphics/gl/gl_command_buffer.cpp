#include "graphics/gl/gl_device.hpp"

#include <glad/glad.h>

#include <algorithm>
#include <cstdint>

namespace graphics::gl
{
    void GlCommandBuffer::begin_render_pass(const rhi::RenderPassDesc& desc)
    {
        const GLuint fbo = dev.framebuffer(desc);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);

        u32 w = 0, h = 0;
        if (desc.colorCount > 0)
        {
            const GlTexture& t = dev.texture(desc.colors[0].texture);
            w = std::max<u32>(t.width >> desc.colors[0].mip, 1);
            h = std::max<u32>(t.height >> desc.colors[0].mip, 1);
        }
        else if (desc.depth.texture)
        {
            const GlTexture& t = dev.texture(desc.depth.texture);
            w = t.width;
            h = t.height;
        }
        glViewport(0, 0, GLsizei(w), GLsizei(h));

        bool clearing = desc.depth.texture && desc.depth.load == rhi::LoadOp::Clear;
        for (u32 i = 0; i < desc.colorCount; ++i)
            clearing |= desc.colors[i].load == rhi::LoadOp::Clear;
        if (!clearing)
            return;

        if (state.scissor || forceState)
        {
            glDisable(GL_SCISSOR_TEST);
            state.scissor = false;
        }
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        const bool swap = fbo == 0;
        for (u32 i = 0; i < desc.colorCount; ++i)
        {
            if (desc.colors[i].load != rhi::LoadOp::Clear)
                continue;
            if (swap)
            {
                const math::vec4& c = desc.colors[i].clear;
                glClearColor(c.x, c.y, c.z, c.w);
                glClear(GL_COLOR_BUFFER_BIT);
            }
            else
                glClearBufferfv(GL_COLOR, GLint(i), &desc.colors[i].clear.x);
        }
        if (desc.depth.texture && desc.depth.load == rhi::LoadOp::Clear)
        {
            glDepthMask(GL_TRUE);
            state.depthWrite = true;
            glClearBufferfv(GL_DEPTH, 0, &desc.depth.clear);
        }
    }

    void GlCommandBuffer::end_render_pass()
    {
        glBindVertexArray(0);
        boundVao = 0;
        geometryVao = geometryVbo = geometryIbo = 0;
    }

    void GlCommandBuffer::begin_compute_pass(const char*) {}

    void GlCommandBuffer::end_compute_pass()
    {
        glUseProgram(0);
        program = 0;
    }

    void GlCommandBuffer::apply(const GlPipeline& p)
    {
        const bool force = forceState;
        forceState = false;

        const GLenum src = blend_factor(p.blend.src), dst = blend_factor(p.blend.dst), op = blend_op(p.blend.op);
        if (force || p.blend.enabled != state.blend)
        {
            p.blend.enabled ? glEnable(GL_BLEND) : glDisable(GL_BLEND);
            state.blend = p.blend.enabled;
        }
        if (p.blend.enabled && (force || src != state.src || dst != state.dst))
        {
            glBlendFunc(src, dst);
            state.src = src;
            state.dst = dst;
        }
        if (p.blend.enabled && (force || op != state.op))
        {
            glBlendEquation(op);
            state.op = op;
        }

        if (force || p.raster.cull != state.cull)
        {
            if (p.raster.cull == rhi::CullMode::None)
                glDisable(GL_CULL_FACE);
            else
            {
                glEnable(GL_CULL_FACE);
                glCullFace(p.raster.cull == rhi::CullMode::Front ? GL_FRONT : GL_BACK);
            }
            state.cull = p.raster.cull;
        }
        if (force || p.raster.wireframe != state.wireframe)
        {
            glPolygonMode(GL_FRONT_AND_BACK, p.raster.wireframe ? GL_LINE : GL_FILL);
            state.wireframe = p.raster.wireframe;
        }
        if (force || p.raster.depthBias != state.depthBias || p.raster.depthBiasConstant != state.biasConstant ||
            p.raster.depthBiasSlope != state.biasSlope)
        {
            if (p.raster.depthBias)
            {
                glEnable(GL_POLYGON_OFFSET_FILL);
                glPolygonOffset(p.raster.depthBiasSlope, p.raster.depthBiasConstant);
            }
            else
                glDisable(GL_POLYGON_OFFSET_FILL);
            state.depthBias = p.raster.depthBias;
            state.biasConstant = p.raster.depthBiasConstant;
            state.biasSlope = p.raster.depthBiasSlope;
        }

        if (force || p.depth.test != state.depthTest)
        {
            p.depth.test ? glEnable(GL_DEPTH_TEST) : glDisable(GL_DEPTH_TEST);
            state.depthTest = p.depth.test;
        }
        if (force || p.depth.write != state.depthWrite)
        {
            glDepthMask(p.depth.write ? GL_TRUE : GL_FALSE);
            state.depthWrite = p.depth.write;
        }
        const GLenum func = compare_op(p.depth.compare);
        if (force || func != state.depthFunc)
        {
            glDepthFunc(func);
            state.depthFunc = func;
        }
        if (force)
        {
            glDisable(GL_SCISSOR_TEST);
            state.scissor = false;
        }
    }

    void GlCommandBuffer::set_pipeline(rhi::PipelineId id)
    {
        if (!id)
        {
            pipeline = nullptr;
            return;
        }
        const GlPipeline& p = dev.pipeline(id);
        pipeline = &p;
        if (p.program != program)
        {
            glUseProgram(p.program);
            program = p.program;
        }
        if (p.vao != boundVao)
        {
            glBindVertexArray(p.vao);
            boundVao = p.vao;
        }
        apply(p);
    }

    void GlCommandBuffer::set_compute_pipeline(rhi::ComputePipelineId id)
    {
        if (!id)
            return;
        const GlComputePipeline& p = dev.compute_pipeline(id);
        if (p.program != program)
        {
            glUseProgram(p.program);
            program = p.program;
        }
    }

    void GlCommandBuffer::bind_uniform_buffer(u32 slot, rhi::BufferId id, std::uint64_t offset, std::uint64_t size)
    {
        GlBuffer& b = dev.buffer(id);
        dev.flush_transient(b);
        glBindBufferRange(GL_UNIFORM_BUFFER, slot, b.name, GLintptr(offset), GLsizeiptr(size ? size : b.size - offset));
    }

    void GlCommandBuffer::bind_storage_buffer(u32 slot, rhi::BufferId id, std::uint64_t offset, std::uint64_t size)
    {
        GlBuffer& b = dev.buffer(id);
        dev.flush_transient(b);
        if (offset == 0 && size == 0)
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, slot, b.name);
        else
            glBindBufferRange(GL_SHADER_STORAGE_BUFFER, slot, b.name, GLintptr(offset),
                              GLsizeiptr(size ? size : b.size - offset));
    }

    void GlCommandBuffer::bind_sampler(u32, rhi::SamplerId) {}

    void GlCommandBuffer::bind_texture(u32 slot, rhi::TextureId texture, rhi::SamplerId sampler, u32)
    {
        const GlTexture& t = dev.texture(texture);
        glBindTextureUnit(slot, t.name);
        const GlSampler* s = dev.sampler(sampler);
        glBindSampler(slot, s ? s->name : 0);
    }

    void GlCommandBuffer::bind_storage_image(u32 slot, rhi::TextureId texture, Access access)
    {
        const GlTexture& t = dev.texture(texture);
        const GLenum a = access == Access::Read    ? GL_READ_ONLY
                         : access == Access::Write ? GL_WRITE_ONLY
                                                   : GL_READ_WRITE;
        glBindImageTexture(slot, t.name, 0, t.type == rhi::TextureType::Cube ? GL_TRUE : GL_FALSE, 0, a,
                           format_info(t.format).internal);
    }

    void GlCommandBuffer::set_vertex_buffer(rhi::BufferId id, std::uint64_t offset)
    {
        if (!id)
        {
            vertexBuffer = 0;
            return;
        }
        GlBuffer& b = dev.buffer(id);
        dev.flush_transient(b);
        vertexBuffer = b.name;
        vertexOffset = offset;
    }

    void GlCommandBuffer::set_index_buffer(rhi::BufferId id, rhi::IndexType type)
    {
        if (!id)
        {
            indexBuffer = 0;
            return;
        }
        GlBuffer& b = dev.buffer(id);
        dev.flush_transient(b);
        indexBuffer = b.name;
        indexType = type == rhi::IndexType::U16 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT;
        indexSize = type == rhi::IndexType::U16 ? 2 : 4;
    }

    void GlCommandBuffer::set_viewport(int x, int y, int width, int height) { glViewport(x, y, width, height); }

    void GlCommandBuffer::set_scissor(bool enabled, int x, int y, int width, int height)
    {
        if (enabled != state.scissor)
        {
            enabled ? glEnable(GL_SCISSOR_TEST) : glDisable(GL_SCISSOR_TEST);
            state.scissor = enabled;
        }
        if (enabled)
            glScissor(x, y, std::max(width, 0), std::max(height, 0));
    }

    void GlCommandBuffer::bind_geometry()
    {
        if (!pipeline)
            return;
        const GLuint vao = pipeline->vao;
        if (vao == geometryVao && vertexBuffer == geometryVbo && indexBuffer == geometryIbo &&
            vertexOffset == geometryOffset)
            return;
        if (pipeline->stride > 0)
            glVertexArrayVertexBuffer(vao, 0, vertexBuffer, GLintptr(vertexOffset), GLsizei(pipeline->stride));
        glVertexArrayElementBuffer(vao, indexBuffer);
        geometryVao = vao;
        geometryVbo = vertexBuffer;
        geometryIbo = indexBuffer;
        geometryOffset = vertexOffset;
    }

    void GlCommandBuffer::draw(u32 vertexCount, u32 instanceCount, u32 firstVertex)
    {
        if (!pipeline)
            return;
        bind_geometry();
        if (instanceCount == 1)
            glDrawArrays(GL_TRIANGLES, GLint(firstVertex), GLsizei(vertexCount));
        else
            glDrawArraysInstanced(GL_TRIANGLES, GLint(firstVertex), GLsizei(vertexCount), GLsizei(instanceCount));
    }

    void GlCommandBuffer::draw_indexed(u32 indexCount, u32 instanceCount, u32 firstIndex, int baseVertex)
    {
        if (!pipeline)
            return;
        bind_geometry();
        glDrawElementsInstancedBaseVertex(GL_TRIANGLES, GLsizei(indexCount), indexType,
                                          reinterpret_cast<const void*>(std::uintptr_t(firstIndex) * indexSize),
                                          GLsizei(instanceCount), GLint(baseVertex));
    }

    void GlCommandBuffer::dispatch(u32 x, u32 y, u32 z) { glDispatchCompute(x, y, z); }

    void GlCommandBuffer::barrier(rhi::Barrier scopes)
    {
        if (scopes == rhi::Barrier::None)
            return;
        if (scopes == rhi::Barrier::All)
        {
            glMemoryBarrier(GL_ALL_BARRIER_BITS);
            return;
        }
        GLbitfield bits = 0;
        const auto add = [&](rhi::Barrier b, GLbitfield gl)
        {
            if (rhi::has_flag(scopes, b))
                bits |= gl;
        };
        add(rhi::Barrier::StorageBuffer, GL_SHADER_STORAGE_BARRIER_BIT);
        add(rhi::Barrier::StorageImage, GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
        add(rhi::Barrier::Uniform, GL_UNIFORM_BARRIER_BIT);
        add(rhi::Barrier::Vertex, GL_VERTEX_ATTRIB_ARRAY_BARRIER_BIT);
        add(rhi::Barrier::Index, GL_ELEMENT_ARRAY_BARRIER_BIT);
        add(rhi::Barrier::Indirect, GL_COMMAND_BARRIER_BIT);
        add(rhi::Barrier::Sampled, GL_TEXTURE_FETCH_BARRIER_BIT);
        add(rhi::Barrier::RenderTarget, GL_FRAMEBUFFER_BARRIER_BIT);
        add(rhi::Barrier::Transfer,
            GL_BUFFER_UPDATE_BARRIER_BIT | GL_TEXTURE_UPDATE_BARRIER_BIT | GL_PIXEL_BUFFER_BARRIER_BIT);
        add(rhi::Barrier::Host, GL_CLIENT_MAPPED_BUFFER_BARRIER_BIT);
        if (bits)
            glMemoryBarrier(bits);
    }

    void GlCommandBuffer::copy_buffer(rhi::BufferId src, std::uint64_t srcOffset, rhi::BufferId dst,
                                      std::uint64_t dstOffset, std::uint64_t size)
    {
        if (size == 0)
            return;
        GlBuffer& s = dev.buffer(src);
        dev.flush_transient(s);
        glCopyNamedBufferSubData(s.name, dev.buffer(dst).name, GLintptr(srcOffset), GLintptr(dstOffset),
                                 GLsizeiptr(size));
    }

    void GlCommandBuffer::fill_buffer(rhi::BufferId buffer, std::uint64_t offset, std::uint64_t size, u8 value)
    {
        if (size == 0)
            return;
        glClearNamedBufferSubData(dev.buffer(buffer).name, GL_R8UI, GLintptr(offset), GLsizeiptr(size), GL_RED_INTEGER,
                                  GL_UNSIGNED_BYTE, &value);
    }

    void GlCommandBuffer::copy_texture(const rhi::TextureRegion& src, const rhi::TextureRegion& dst)
    {
        const GlTexture& s = dev.texture(src.texture);
        const GlTexture& d = dev.texture(dst.texture);
        const u32 w = src.width ? src.width : std::max<u32>(s.width >> src.mip, 1);
        const u32 h = src.height ? src.height : std::max<u32>(s.height >> src.mip, 1);
        glCopyImageSubData(s.name, s.target, GLint(src.mip), GLint(src.x), GLint(src.y), GLint(src.slice), d.name,
                           d.target, GLint(dst.mip), GLint(dst.x), GLint(dst.y), GLint(dst.slice), GLsizei(w),
                           GLsizei(h), 1);
    }

    void GlCommandBuffer::blit_texture(const rhi::TextureRegion& src, const rhi::TextureRegion& dst, rhi::Filter filter)
    {
        const GlTexture& s = dev.texture(src.texture);
        const GlTexture& d = dev.texture(dst.texture);
        const u32 sw = src.width ? src.width : std::max<u32>(s.width >> src.mip, 1);
        const u32 sh = src.height ? src.height : std::max<u32>(s.height >> src.mip, 1);
        const u32 dw = dst.width ? dst.width : std::max<u32>(d.width >> dst.mip, 1);
        const u32 dh = dst.height ? dst.height : std::max<u32>(d.height >> dst.mip, 1);
        const GLuint readFbo = dev.framebuffer_for(src);
        const GLuint drawFbo = dev.framebuffer_for(dst);
        if (state.scissor)
        {
            glDisable(GL_SCISSOR_TEST);
            state.scissor = false;
        }
        glDisable(GL_FRAMEBUFFER_SRGB);
        const GLbitfield mask = is_depth_format(s.format) ? GL_DEPTH_BUFFER_BIT : GL_COLOR_BUFFER_BIT;
        glBlitNamedFramebuffer(readFbo, drawFbo, GLint(src.x), GLint(src.y), GLint(src.x + sw), GLint(src.y + sh),
                               GLint(dst.x), GLint(dst.y), GLint(dst.x + dw), GLint(dst.y + dh), mask,
                               filter == rhi::Filter::Linear && mask == GL_COLOR_BUFFER_BIT ? GL_LINEAR : GL_NEAREST);
        glEnable(GL_FRAMEBUFFER_SRGB);
    }

    void GlCommandBuffer::copy_texture_to_buffer(const rhi::TextureRegion& src, rhi::BufferId dst,
                                                 std::uint64_t dstOffset)
    {
        const GlTexture& s = dev.texture(src.texture);
        const GlBuffer& b = dev.buffer(dst);
        const FormatInfo f = format_info(s.format);
        const u32 w = src.width ? src.width : std::max<u32>(s.width >> src.mip, 1);
        const u32 h = src.height ? src.height : std::max<u32>(s.height >> src.mip, 1);
        glMemoryBarrier(GL_TEXTURE_UPDATE_BARRIER_BIT | GL_FRAMEBUFFER_BARRIER_BIT);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, b.name);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glGetTextureSubImage(s.name, GLint(src.mip), GLint(src.x), GLint(src.y), GLint(src.slice), GLsizei(w),
                             GLsizei(h), 1, f.format, f.type, GLsizei(b.size - dstOffset),
                             reinterpret_cast<void*>(std::uintptr_t(dstOffset)));
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    }

    void GlCommandBuffer::generate_mipmaps(rhi::TextureId texture)
    {
        glGenerateTextureMipmap(dev.texture(texture).name);
    }

    void GlCommandBuffer::write_timestamp(u32 query)
    {
        if (query)
            glQueryCounter(query, GL_TIMESTAMP);
    }

    void GlCommandBuffer::push_debug_group(const char* label)
    {
        if (glPushDebugGroup && label)
            glPushDebugGroup(GL_DEBUG_SOURCE_APPLICATION, 0, -1, label);
    }

    void GlCommandBuffer::pop_debug_group()
    {
        if (glPopDebugGroup)
            glPopDebugGroup();
    }
}
