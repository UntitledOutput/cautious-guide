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
        pipeline = nullptr;
        computePipeline = nullptr;
        reset_bindings();
    }

    void MtlCommandBuffer::reset_bindings()
    {
        bufferSlots.fill({});
        textureSlots.fill(nullptr);
        samplerSlots.fill(nullptr);
        vertexBuffer = nullptr;
        vertexOffset = 0;
        indexBuffer = nullptr;
        renderStateDirty = true;
        computeStateDirty = true;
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
        render->setFrontFacingWinding(MTL::WindingClockwise);
        pipeline = nullptr;
        vertexBuffer = nullptr;
        vertexOffset = 0;
        renderStateDirty = true;
    }

    void MtlCommandBuffer::end_render_pass()
    {
        if (render)
        {
            render->endEncoding();
            render = nullptr;
        }
        pipeline = nullptr;
    }

    void MtlCommandBuffer::begin_compute_pass(const char*)
    {
        inComputePass = true;
        computePipeline = nullptr;
    }

    void MtlCommandBuffer::end_compute_pass()
    {
        if (compute)
        {
            compute->endEncoding();
            compute = nullptr;
        }
        inComputePass = false;
        computePipeline = nullptr;
    }

    void MtlCommandBuffer::set_pipeline(rhi::PipelineId id)
    {
        pipeline = render ? dev.pipeline(id) : nullptr;
        if (!pipeline)
            return;
        render->setRenderPipelineState(pipeline->state);
        render->setDepthStencilState(pipeline->depth);
        render->setCullMode(pipeline->cull);
        render->setTriangleFillMode(pipeline->fill);
        if (pipeline->depthBias)
            render->setDepthBias(pipeline->biasConstant, pipeline->biasSlope, 0.0f);
        else
            render->setDepthBias(0.0f, 0.0f, 0.0f);
        if (pipeline->defaultAttributes)
            render->setVertexBuffer(dev.empty_buffer(), 0, default_attribute_slot);
        renderStateDirty = true;
    }

    void MtlCommandBuffer::set_compute_pipeline(rhi::ComputePipelineId id)
    {
        computePipeline = inComputePass ? dev.compute_pipeline(id) : nullptr;
        computeStateDirty = true;
    }

    void MtlCommandBuffer::bind_uniform_buffer(u32 slot, rhi::BufferId buffer, std::uint64_t offset, std::uint64_t)
    {
        if (slot >= max_buffer_slots)
            return;
        MtlBuffer& b = dev.buffer(buffer);
        b.lastUse = dev.frame_serial();
        bufferSlots[slot] = {b.buffer, offset};
        renderStateDirty = computeStateDirty = true;
    }

    void MtlCommandBuffer::bind_storage_buffer(u32 slot, rhi::BufferId buffer, std::uint64_t offset, std::uint64_t size)
    {
        bind_uniform_buffer(slot, buffer, offset, size);
    }

    void MtlCommandBuffer::bind_texture(u32 slot, rhi::TextureId texture, rhi::SamplerId sampler, u32 samplerSlot)
    {
        if (slot < max_texture_slots)
            textureSlots[slot] = dev.texture(texture).texture;
        if (samplerSlot < max_sampler_slots)
            if (const MtlSampler* s = dev.sampler(sampler))
                samplerSlots[samplerSlot] = s->state;
        renderStateDirty = computeStateDirty = true;
    }

    void MtlCommandBuffer::bind_sampler(u32 slot, rhi::SamplerId sampler)
    {
        if (slot >= max_sampler_slots)
            return;
        const MtlSampler* s = dev.sampler(sampler);
        samplerSlots[slot] = s ? s->state : nullptr;
        renderStateDirty = computeStateDirty = true;
    }

    void MtlCommandBuffer::bind_storage_image(u32 slot, rhi::TextureId texture, Access)
    {
        if (slot < max_texture_slots)
            textureSlots[slot] = dev.texture(texture).texture;
        computeStateDirty = renderStateDirty = true;
    }

    void MtlCommandBuffer::set_vertex_buffer(rhi::BufferId buffer, std::uint64_t offset)
    {
        MtlBuffer& b = dev.buffer(buffer);
        b.lastUse = dev.frame_serial();
        if (render && (vertexBuffer != b.buffer || vertexOffset != offset))
            render->setVertexBuffer(b.buffer, NS::UInteger(offset), vertex_buffer_slot);
        vertexBuffer = b.buffer;
        vertexOffset = offset;
    }

    void MtlCommandBuffer::set_index_buffer(rhi::BufferId buffer, rhi::IndexType type)
    {
        MtlBuffer& b = dev.buffer(buffer);
        b.lastUse = dev.frame_serial();
        indexBuffer = b.buffer;
        indexType = type == rhi::IndexType::U16 ? MTL::IndexTypeUInt16 : MTL::IndexTypeUInt32;
        indexSize = type == rhi::IndexType::U16 ? 2 : 4;
    }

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

    MTL::Buffer* MtlCommandBuffer::slot_buffer(u32 slot, std::uint64_t& offset) const
    {
        offset = 0;
        if (slot >= max_buffer_slots || !bufferSlots[slot].buffer)
            return dev.empty_buffer();
        offset = bufferSlots[slot].offset;
        return bufferSlots[slot].buffer;
    }

    MTL::Texture* MtlCommandBuffer::slot_texture(const rhi::ShaderBinding& b) const
    {
        MTL::Texture* t = b.slot < max_texture_slots ? textureSlots[b.slot] : nullptr;
        if (t)
        {
            const MTL::TextureType want = b.textureType == rhi::TextureType::Cube         ? MTL::TextureTypeCube
                                          : b.textureType == rhi::TextureType::Tex2DArray ? MTL::TextureType2DArray
                                                                                          : MTL::TextureType2D;
            if (t->textureType() == want)
                return t;
        }
        return b.kind == rhi::BindingKind::StorageImage ? nullptr : dev.empty_texture(b.textureType);
    }

    MTL::SamplerState* MtlCommandBuffer::slot_sampler(u32 slot) const
    {
        MTL::SamplerState* s = slot < max_sampler_slots ? samplerSlots[slot] : nullptr;
        return s ? s : dev.empty_sampler();
    }

    void MtlCommandBuffer::apply_render_bindings()
    {
        if (!renderStateDirty)
            return;
        renderStateDirty = false;
        for (const rhi::ShaderBinding& b : pipeline->bindings)
        {
            switch (b.kind)
            {
                case rhi::BindingKind::UniformBuffer:
                case rhi::BindingKind::StorageBuffer:
                {
                    std::uint64_t offset = 0;
                    MTL::Buffer* buf = slot_buffer(b.slot, offset);
                    render->setVertexBuffer(buf, NS::UInteger(offset), b.slot);
                    render->setFragmentBuffer(buf, NS::UInteger(offset), b.slot);
                    break;
                }
                case rhi::BindingKind::Texture:
                case rhi::BindingKind::StorageImage:
                {
                    MTL::Texture* t = slot_texture(b);
                    render->setVertexTexture(t, b.slot);
                    render->setFragmentTexture(t, b.slot);
                    if (b.combined && b.samplerSlot < max_sampler_slots)
                    {
                        MTL::SamplerState* s = slot_sampler(b.samplerSlot);
                        render->setVertexSamplerState(s, b.samplerSlot);
                        render->setFragmentSamplerState(s, b.samplerSlot);
                    }
                    break;
                }
                case rhi::BindingKind::Sampler:
                {
                    MTL::SamplerState* s = slot_sampler(b.slot);
                    render->setVertexSamplerState(s, b.slot);
                    render->setFragmentSamplerState(s, b.slot);
                    break;
                }
            }
        }
    }

    void MtlCommandBuffer::apply_compute_bindings()
    {
        if (!computeStateDirty)
            return;
        computeStateDirty = false;
        compute->setComputePipelineState(computePipeline->state);
        for (const rhi::ShaderBinding& b : computePipeline->bindings)
        {
            switch (b.kind)
            {
                case rhi::BindingKind::UniformBuffer:
                case rhi::BindingKind::StorageBuffer:
                {
                    std::uint64_t offset = 0;
                    MTL::Buffer* buf = slot_buffer(b.slot, offset);
                    compute->setBuffer(buf, NS::UInteger(offset), b.slot);
                    break;
                }
                case rhi::BindingKind::Texture:
                case rhi::BindingKind::StorageImage:
                    compute->setTexture(slot_texture(b), b.slot);
                    if (b.combined && b.samplerSlot < max_sampler_slots)
                        compute->setSamplerState(slot_sampler(b.samplerSlot), b.samplerSlot);
                    break;
                case rhi::BindingKind::Sampler:
                    compute->setSamplerState(slot_sampler(b.slot), b.slot);
                    break;
            }
        }
    }

    void MtlCommandBuffer::draw(u32 vertexCount, u32 instanceCount, u32 firstVertex)
    {
        if (!render || !pipeline || vertexCount == 0 || instanceCount == 0)
            return;
        if (pipeline->vertexBuffer && !vertexBuffer)
            return;
        apply_render_bindings();
        render->drawPrimitives(MTL::PrimitiveTypeTriangle, NS::UInteger(firstVertex), NS::UInteger(vertexCount),
                               NS::UInteger(instanceCount));
    }

    void MtlCommandBuffer::draw_indexed(u32 indexCount, u32 instanceCount, u32 firstIndex, int baseVertex)
    {
        if (!render || !pipeline || !indexBuffer || indexCount == 0 || instanceCount == 0)
            return;
        if (pipeline->vertexBuffer && !vertexBuffer)
            return;
        apply_render_bindings();
        render->drawIndexedPrimitives(MTL::PrimitiveTypeTriangle, NS::UInteger(indexCount), indexType, indexBuffer,
                                      NS::UInteger(firstIndex) * indexSize, NS::UInteger(instanceCount),
                                      NS::Integer(baseVertex), 0);
    }

    void MtlCommandBuffer::dispatch(u32 x, u32 y, u32 z)
    {
        if (!inComputePass || !computePipeline || x == 0 || y == 0 || z == 0)
            return;
        if (!compute)
        {
            end_encoders();
            compute = commandBuffer->computeCommandEncoder();
            computeStateDirty = true;
        }
        apply_compute_bindings();
        const u32* ls = computePipeline->localSize;
        compute->dispatchThreadgroups(MTL::Size(x, y, z), MTL::Size(ls[0], ls[1], ls[2]));
    }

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
        const bool direct = !b.cpuVisible || dev.caps().unifiedMemory;
        MTL::Buffer* target = direct ? b.buffer : dev.readback_copy(b, row * h);
        const NS::UInteger offset = direct ? NS::UInteger(dstOffset) : 0;
        blit_encoder()->copyFromTexture(s.texture, src.slice, src.mip, MTL::Origin(src.x, src.y, 0), MTL::Size(w, h, 1),
                                        target, offset, row, row * h);
        if (!direct)
            blit_encoder()->copyFromBuffer(target, 0, b.buffer, NS::UInteger(dstOffset), row * h);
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

    void MtlCommandBuffer::write_timestamp(u32 query)
    {
        MTL::CounterSampleBuffer* buffer = dev.timestamp_buffer();
        if (!buffer || query == 0 || !commandBuffer)
            return;
        if (render)
            render->sampleCountersInBuffer(buffer, query, true);
        else if (compute)
            compute->sampleCountersInBuffer(buffer, query, true);
        else
            blit_encoder()->sampleCountersInBuffer(buffer, query, true);
    }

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
