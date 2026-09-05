#include "graphics/mtl/mtl_device.hpp"

#include <algorithm>
#include <cstdint>
#include <stdexcept>

namespace graphics::mtl
{
    namespace
    {
        MTL::LoadAction load_action(rhi::LoadOp op)
        {
            switch (op)
            {
                case rhi::LoadOp::Load:
                    return MTL::LoadActionLoad;
                case rhi::LoadOp::Clear:
                    return MTL::LoadActionClear;
                case rhi::LoadOp::DontCare:
                    return MTL::LoadActionDontCare;
            }
            return MTL::LoadActionDontCare;
        }

        constexpr u32 small_mip_limit = 8;

        MTL::StoreAction store_action(rhi::StoreOp op)
        {
            return op == rhi::StoreOp::Store ? MTL::StoreActionStore : MTL::StoreActionDontCare;
        }
    }

    void MtlCommandBuffer::start(MTL::CommandBuffer* cb)
    {
        commandBuffer = cb;
        render = nullptr;
        compute = nullptr;
        blit = nullptr;
        inComputePass = false;
        pipelineBound = false;
        computeBound = false;
    }

    void MtlCommandBuffer::end_encoders()
    {
        if (render)
        {
            render->endEncoding();
            render = nullptr;
        }
        if (compute)
        {
            compute->endEncoding();
            compute = nullptr;
        }
        if (blit)
        {
            blit->endEncoding();
            blit = nullptr;
        }
    }

    MTL::CommandBuffer* MtlCommandBuffer::finish()
    {
        end_encoders();
        MTL::CommandBuffer* cb = commandBuffer;
        commandBuffer = nullptr;
        return cb;
    }

    MTL::BlitCommandEncoder* MtlCommandBuffer::blit_encoder()
    {
        if (render)
            throw std::runtime_error("[metal] transfer recorded inside a render pass");
        if (compute)
        {
            compute->endEncoding();
            compute = nullptr;
        }
        if (!blit)
            blit = commandBuffer->blitCommandEncoder();
        return blit;
    }

    void MtlCommandBuffer::begin_render_pass(const rhi::RenderPassDesc& desc)
    {
        end_encoders();
        MTL::RenderPassDescriptor* pass = MTL::RenderPassDescriptor::renderPassDescriptor();
        passWidth = passHeight = 0;
        for (u32 i = 0; i < desc.colorCount; ++i)
        {
            const rhi::ColorAttachment& c = desc.colors[i];
            MtlTexture& t = dev.texture(c.texture);
            auto* a = pass->colorAttachments()->object(i);
            a->setTexture(t.texture);
            a->setLevel(c.mip);
            a->setSlice(c.slice);
            a->setLoadAction(load_action(c.load));
            a->setStoreAction(store_action(c.store));
            a->setClearColor(MTL::ClearColor(c.clear.x, c.clear.y, c.clear.z, c.clear.w));
            if (i == 0)
            {
                passWidth = std::max<u32>(t.width >> c.mip, 1);
                passHeight = std::max<u32>(t.height >> c.mip, 1);
            }
        }
        if (desc.depth.texture)
        {
            MtlTexture& t = dev.texture(desc.depth.texture);
            auto* d = pass->depthAttachment();
            d->setTexture(t.texture);
            d->setLoadAction(load_action(desc.depth.load));
            d->setStoreAction(store_action(desc.depth.store));
            d->setClearDepth(desc.depth.clear);
            if (has_stencil(t.format))
            {
                auto* s = pass->stencilAttachment();
                s->setTexture(t.texture);
                s->setLoadAction(desc.depth.load == rhi::LoadOp::Load ? MTL::LoadActionLoad : MTL::LoadActionClear);
                s->setStoreAction(store_action(desc.depth.store));
                s->setClearStencil(0);
            }
            if (desc.colorCount == 0)
            {
                passWidth = t.width;
                passHeight = t.height;
            }
        }
        render = commandBuffer->renderCommandEncoder(pass);
        if (desc.label)
            render->setLabel(NS::String::string(desc.label, NS::UTF8StringEncoding));
        pipelineBound = false;
    }

    void MtlCommandBuffer::end_render_pass()
    {
        if (render)
        {
            render->endEncoding();
            render = nullptr;
        }
        pipelineBound = false;
    }

    void MtlCommandBuffer::begin_compute_pass(const char*)
    {
        inComputePass = true;
        computeBound = false;
    }

    void MtlCommandBuffer::end_compute_pass()
    {
        if (compute)
        {
            compute->endEncoding();
            compute = nullptr;
        }
        inComputePass = false;
        computeBound = false;
    }

    void MtlCommandBuffer::set_pipeline(rhi::PipelineId pipeline) { pipelineBound = bool(pipeline) && render; }

    void MtlCommandBuffer::set_compute_pipeline(rhi::ComputePipelineId pipeline)
    {
        computeBound = bool(pipeline) && inComputePass;
    }

    void MtlCommandBuffer::bind_uniform_buffer(u32, rhi::BufferId, std::uint64_t, std::uint64_t) {}

    void MtlCommandBuffer::bind_storage_buffer(u32, rhi::BufferId buffer, std::uint64_t, std::uint64_t)
    {
        if (MtlBuffer* b = &dev.buffer(buffer))
            b->lastUse = dev.frame_serial();
    }

    void MtlCommandBuffer::bind_texture(u32, rhi::TextureId, rhi::SamplerId) {}

    void MtlCommandBuffer::bind_storage_image(u32, rhi::TextureId, Access) {}

    void MtlCommandBuffer::set_vertex_buffer(rhi::BufferId, std::uint64_t) {}

    void MtlCommandBuffer::set_index_buffer(rhi::BufferId, rhi::IndexType) {}

    void MtlCommandBuffer::set_viewport(int x, int y, int width, int height)
    {
        if (render)
            render->setViewport(MTL::Viewport{double(x), double(y), double(width), double(height), 0.0, 1.0});
    }

    void MtlCommandBuffer::set_scissor(bool enabled, int x, int y, int width, int height)
    {
        if (!render)
            return;
        if (!enabled)
        {
            render->setScissorRect(MTL::ScissorRect{0, 0, passWidth, passHeight});
            return;
        }
        const int x0 = std::clamp(x, 0, int(passWidth)), y0 = std::clamp(y, 0, int(passHeight));
        const int x1 = std::clamp(x + width, x0, int(passWidth)), y1 = std::clamp(y + height, y0, int(passHeight));
        render->setScissorRect(
            MTL::ScissorRect{NS::UInteger(x0), NS::UInteger(y0), NS::UInteger(x1 - x0), NS::UInteger(y1 - y0)});
    }

    void MtlCommandBuffer::draw(u32, u32, u32) {}

    void MtlCommandBuffer::draw_indexed(u32, u32, u32, int) {}

    void MtlCommandBuffer::dispatch(u32, u32, u32) {}

    void MtlCommandBuffer::barrier(rhi::Barrier scopes)
    {
        if (compute && scopes != rhi::Barrier::None)
            compute->memoryBarrier(MTL::BarrierScopeBuffers | MTL::BarrierScopeTextures);
    }

    void MtlCommandBuffer::copy_buffer(rhi::BufferId src, std::uint64_t srcOffset, rhi::BufferId dst,
                                       std::uint64_t dstOffset, std::uint64_t size)
    {
        if (size == 0)
            return;
        MtlBuffer& d = dev.buffer(dst);
        blit_encoder()->copyFromBuffer(dev.buffer(src).buffer, NS::UInteger(srcOffset), d.buffer,
                                       NS::UInteger(dstOffset), NS::UInteger(size));
        d.lastUse = dev.frame_serial();
    }

    void MtlCommandBuffer::fill_buffer(rhi::BufferId buffer, std::uint64_t offset, std::uint64_t size, u8 value)
    {
        if (size == 0)
            return;
        MtlBuffer& b = dev.buffer(buffer);
        blit_encoder()->fillBuffer(b.buffer, NS::Range::Make(NS::UInteger(offset), NS::UInteger(size)), value);
        b.lastUse = dev.frame_serial();
    }

    void MtlCommandBuffer::copy_texture(const rhi::TextureRegion& src, const rhi::TextureRegion& dst)
    {
        MtlTexture& s = dev.texture(src.texture);
        MtlTexture& d = dev.texture(dst.texture);
        const u32 w = src.width ? src.width : std::max<u32>(s.width >> src.mip, 1);
        const u32 h = src.height ? src.height : std::max<u32>(s.height >> src.mip, 1);
        blit_encoder()->copyFromTexture(s.texture, src.slice, src.mip, MTL::Origin(src.x, src.y, 0), MTL::Size(w, h, 1),
                                        d.texture, dst.slice, dst.mip, MTL::Origin(dst.x, dst.y, 0));
    }

    void MtlCommandBuffer::blit_texture(const rhi::TextureRegion& src, const rhi::TextureRegion& dst,
                                        rhi::Filter filter)
    {
        MtlTexture& s = dev.texture(src.texture);
        MtlTexture& d = dev.texture(dst.texture);
        const u32 sw = src.width ? src.width : std::max<u32>(s.width >> src.mip, 1);
        const u32 sh = src.height ? src.height : std::max<u32>(s.height >> src.mip, 1);
        const u32 dw = dst.width ? dst.width : std::max<u32>(d.width >> dst.mip, 1);
        const u32 dh = dst.height ? dst.height : std::max<u32>(d.height >> dst.mip, 1);

        if (!d.swapchain && s.native == d.native && sw == dw && sh == dh)
        {
            copy_texture(src, dst);
            return;
        }

        const float fw = float(std::max<u32>(s.width >> src.mip, 1)), fh = float(std::max<u32>(s.height >> src.mip, 1));
        const float rect[4] = {float(src.x) / fw, float(src.y) / fh, float(sw) / fw, float(sh) / fh};
        const bool whole = dst.x == 0 && dst.y == 0 && dw == std::max<u32>(d.width >> dst.mip, 1) &&
                           dh == std::max<u32>(d.height >> dst.mip, 1);
        draw_blit(s.texture, rect, d, dst.mip, dst.slice, dst.x, dst.y, dw, dh, whole, filter);
    }

    void MtlCommandBuffer::draw_blit(MTL::Texture* source, const float* rect, const MtlTexture& d, u32 mip, u32 slice,
                                     u32 x, u32 y, u32 width, u32 height, bool whole, rhi::Filter filter)
    {
        end_encoders();
        MTL::RenderPassDescriptor* pass = MTL::RenderPassDescriptor::renderPassDescriptor();
        auto* a = pass->colorAttachments()->object(0);
        a->setTexture(d.texture);
        a->setLevel(mip);
        a->setSlice(slice);
        a->setLoadAction(whole ? MTL::LoadActionDontCare : MTL::LoadActionLoad);
        a->setStoreAction(MTL::StoreActionStore);

        MTL::RenderCommandEncoder* e = commandBuffer->renderCommandEncoder(pass);
        e->setLabel(NS::String::string("blit", NS::UTF8StringEncoding));
        e->setRenderPipelineState(dev.blit_pipeline(d.native));
        e->setViewport(MTL::Viewport{double(x), double(y), double(width), double(height), 0.0, 1.0});
        e->setVertexBytes(rect, sizeof(float) * 4, 0);
        const u32 flip = d.swapchain ? 1u : 0u;
        e->setFragmentBytes(&flip, sizeof(flip), 0);
        e->setFragmentTexture(source, 0);
        e->setFragmentSamplerState(dev.blit_sampler(filter), 0);
        e->drawPrimitives(MTL::PrimitiveTypeTriangle, NS::UInteger(0), NS::UInteger(3));
        e->endEncoding();
    }

    void MtlCommandBuffer::copy_texture_to_buffer(const rhi::TextureRegion& src, rhi::BufferId dst,
                                                  std::uint64_t dstOffset)
    {
        MtlTexture& s = dev.texture(src.texture);
        MtlBuffer& b = dev.buffer(dst);
        const u32 w = src.width ? src.width : std::max<u32>(s.width >> src.mip, 1);
        const u32 h = src.height ? src.height : std::max<u32>(s.height >> src.mip, 1);
        const NS::UInteger row = NS::UInteger(w) * native_pixel_size(s.format);
        blit_encoder()->copyFromTexture(s.texture, src.slice, src.mip, MTL::Origin(src.x, src.y, 0), MTL::Size(w, h, 1),
                                        b.buffer, NS::UInteger(dstOffset), row, row * h);
        b.lastUse = dev.frame_serial();
    }

    void MtlCommandBuffer::generate_mipmaps(rhi::TextureId texture)
    {
        MtlTexture& t = dev.texture(texture);
        if (t.mips <= 1)
            return;
        if (t.type == rhi::TextureType::Cube || std::max(t.width, t.height) > small_mip_limit)
        {
            blit_encoder()->generateMipmaps(t.texture);
            return;
        }
        const float rect[4] = {0.0f, 0.0f, 1.0f, 1.0f};
        for (u32 m = 1; m < t.mips; ++m)
        {
            MTL::Texture* view = t.texture->newTextureView(t.native, MTL::TextureType2D, NS::Range::Make(m - 1, 1),
                                                           NS::Range::Make(0, 1));
            draw_blit(view, rect, t, m, 0, 0, 0, std::max<u32>(t.width >> m, 1), std::max<u32>(t.height >> m, 1), true,
                      rhi::Filter::Linear);
            view->release();
        }
    }

    void MtlCommandBuffer::write_timestamp(u32) {}

    void MtlCommandBuffer::push_debug_group(const char* label)
    {
        if (commandBuffer && label)
            commandBuffer->pushDebugGroup(NS::String::string(label, NS::UTF8StringEncoding));
    }

    void MtlCommandBuffer::pop_debug_group()
    {
        if (commandBuffer)
            commandBuffer->popDebugGroup();
    }
}
