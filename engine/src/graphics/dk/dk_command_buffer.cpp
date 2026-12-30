#include "graphics/dk/dk_device.hpp"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace graphics::dk
{
    namespace
    {
        // the driver refuses a submission that got split into too many pieces
        constexpr u32 barriers_per_submit = 64;

        // colour spaces dont matter to a plain copy
        DkImageFormat plain_format(PixelFormat f)
        {
            switch (f)
            {
                case PixelFormat::RGB8Srgb:
                case PixelFormat::RGBA8Srgb:
                    return DkImageFormat_RGBA8_Unorm;
                case PixelFormat::BGRA8Srgb:
                    return DkImageFormat_BGRA8_Unorm;
                case PixelFormat::Depth32F:
                    return DkImageFormat_R32_Float;
                case PixelFormat::Depth24Stencil8:
                    return DkImageFormat_RGBA8_Unorm;
                case PixelFormat::Depth32FStencil8:
                    return DkImageFormat_RG32_Float;
                default:
                    return native_format(f);
            }
        }

        DkImageRect region_rect(const GpuTexture& t, const rhi::TextureRegion& r)
        {
            DkImageRect rect{};
            rect.x = r.x;
            rect.y = r.y;
            rect.width = r.width ? r.width : std::max<u32>(t.width >> r.mip, 1);
            rect.height = r.height ? r.height : std::max<u32>(t.height >> r.mip, 1);
            rect.depth = 1;
            return rect;
        }

        bool same(const DkBufExtents& a, const DkBufExtents& b) { return a.addr == b.addr && a.size == b.size; }
    }

    DkImageView slice_view(const GpuTexture& t, u32 mip, u32 slice)
    {
        DkImageView view;
        dkImageViewDefaults(&view, &t.image);
        view.type = DkImageType_2D;
        view.mipLevelOffset = u8(mip);
        view.mipLevelCount = 1;
        view.layerOffset = u16(slice);
        return view;
    }

    void Deko3dCommandBuffer::start(DkCmdBuf list)
    {
        cmd = list;
        dev.bind_descriptor_sets(cmd);

        // new textures may have written new descriptors since the last list
        dkCmdBufBarrier(cmd, DkBarrier_None, DkInvalidateFlags_Descriptors);
        workPending = copyPending = true;
        fullBarriers = 0;
        forget_bound_state();
    }

    void Deko3dCommandBuffer::reset_slots()
    {
        pipeline = {};
        computePipeline = {};
        uniformSlots.fill({DK_GPU_ADDR_INVALID, 0});
        storageSlots.fill({DK_GPU_ADDR_INVALID, 0});
        textureSlots.fill({});
        imageSlots.fill(no_descriptor);
        vertexBuffer = {DK_GPU_ADDR_INVALID, 0};
        indexBuffer = DK_GPU_ADDR_INVALID;
        forget_bound_state();
    }

    void Deko3dCommandBuffer::forget_bound_state()
    {
        bindingsDirty = vertexDirty = indexDirty = pipelineDirty = true;
        for (BoundStage& s : bound)
        {
            s.uniforms.fill({DK_GPU_ADDR_INVALID, 0});
            s.storage.fill({DK_GPU_ADDR_INVALID, 0});
            s.textures.fill(UINT32_MAX);
            s.images.fill(UINT32_MAX);
        }
    }

    void Deko3dCommandBuffer::split_long_list()
    {
        if (!inRenderPass && fullBarriers >= barriers_per_submit)
            dev.submit();
    }

    void Deko3dCommandBuffer::prepare_copy(bool afterCopies)
    {
        split_long_list();
        if (workPending || (afterCopies && copyPending))
        {
            dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
            ++fullBarriers;
        }
        workPending = false;
        copyPending = true;
    }

    void Deko3dCommandBuffer::prepare_work()
    {
        if (copyPending)
        {
            dkCmdBufBarrier(cmd, DkBarrier_Full,
                            DkInvalidateFlags_Image | DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors |
                                DkInvalidateFlags_L2Cache);
            ++fullBarriers;
        }
        copyPending = false;
        workPending = true;
    }

    void Deko3dCommandBuffer::copy_outside_pass(const char* what) const
    {
        if (inRenderPass)
            throw std::runtime_error(std::string("[deko3d] ") + what + " inside a render pass");
    }

    void Deko3dCommandBuffer::upload(const GpuTexture& t, const rhi::TextureRegion& region, DkGpuAddr from)
    {
        prepare_copy(false);
        const DkImageView view = slice_view(t, region.mip, region.slice);
        const DkImageRect rect = region_rect(t, region);
        const DkCopyBuf source{from, 0, 0};
        dkCmdBufCopyBufferToImage(cmd, &source, &view, &rect, 0);
    }

    void Deko3dCommandBuffer::download(const GpuTexture& t, const rhi::TextureRegion& region, DkGpuAddr to)
    {
        prepare_copy(true);
        const DkImageView view = slice_view(t, region.mip, region.slice);
        const DkImageRect rect = region_rect(t, region);
        const DkCopyBuf target{to, 0, 0};
        dkCmdBufCopyImageToBuffer(cmd, &view, &rect, &target, 0);
    }

    void Deko3dCommandBuffer::copy_memory(DkGpuAddr from, DkGpuAddr to, u64 size, bool afterCopies)
    {
        prepare_copy(afterCopies);
        dkCmdBufCopyBuffer(cmd, from, to, u32(size));
    }

    void Deko3dCommandBuffer::begin_render_pass(const rhi::RenderPassDesc& desc)
    {
        if (inRenderPass)
            throw std::runtime_error("[deko3d] render pass inside a render pass");
        split_long_list();
        if (copyPending)
            prepare_work();
        else if (workPending)
            dkCmdBufBarrier(cmd, DkBarrier_Primitives, DkInvalidateFlags_Image | DkInvalidateFlags_Shader);
        workPending = true;

        std::array<DkImageView, rhi::max_color_attachments> views;
        std::array<const DkImageView*, rhi::max_color_attachments> targets{};
        passWidth = passHeight = 0;
        for (u32 i = 0; i < desc.colorCount; ++i)
        {
            const rhi::ColorAttachment& a = desc.colors[i];
            const GpuTexture& t = dev.texture(a.texture);
            views[i] = slice_view(t, a.mip, a.slice);
            targets[i] = &views[i];
            if (i == 0)
            {
                passWidth = std::max<u32>(t.width >> a.mip, 1);
                passHeight = std::max<u32>(t.height >> a.mip, 1);
            }
        }

        DkImageView depth;
        passHasDepth = bool(desc.depth.texture);
        if (passHasDepth)
        {
            const GpuTexture& t = dev.texture(desc.depth.texture);
            depth = slice_view(t, 0, 0);
            if (desc.colorCount == 0)
            {
                passWidth = t.width;
                passHeight = t.height;
            }

            // the coarse depth still belongs to whatever was bound before
            if (desc.depth.load == rhi::LoadOp::Load)
                dkCmdBufBarrier(cmd, DkBarrier_None, DkInvalidateFlags_Zcull);
        }
        dkCmdBufBindRenderTargets(cmd, targets.data(), desc.colorCount, passHasDepth ? &depth : nullptr);

        inRenderPass = true;
        pipeline = {};
        vertexBuffer = {DK_GPU_ADDR_INVALID, 0};
        pipelineDirty = vertexDirty = true;
        set_viewport(0, 0, int(passWidth), int(passHeight));
        set_scissor(false, 0, 0, 0, 0);

        // clear what asked for it
        for (u32 i = 0; i < desc.colorCount; ++i)
            if (desc.colors[i].load == rhi::LoadOp::Clear)
                dkCmdBufClearColor(cmd, i, DkColorMask_RGBA, &desc.colors[i].clear.x);
        if (passHasDepth && desc.depth.load != rhi::LoadOp::Load)
            dkCmdBufClearDepthStencil(cmd, desc.depth.load == rhi::LoadOp::Clear, desc.depth.clear, 0xFF, 0);
    }

    void Deko3dCommandBuffer::end_render_pass() { inRenderPass = false; }

    void Deko3dCommandBuffer::begin_compute_pass(const char*)
    {
        copy_outside_pass("compute");
        inComputePass = true;
    }

    void Deko3dCommandBuffer::end_compute_pass() { inComputePass = false; }

    void Deko3dCommandBuffer::set_pipeline(rhi::PipelineId id)
    {
        if (pipeline == id && !pipelineDirty)
            return;
        pipeline = id;
        pipelineDirty = bindingsDirty = true;
    }

    void Deko3dCommandBuffer::set_compute_pipeline(rhi::ComputePipelineId id)
    {
        computePipeline = id;
        bindingsDirty = true;
    }

    void Deko3dCommandBuffer::bind_uniform_buffer(u32 slot, rhi::BufferId id, std::uint64_t offset, std::uint64_t size)
    {
        if (slot >= uniformSlots.size())
            return;
        GpuBuffer& b = dev.buffer(id);
        b.lastUse = dev.frame_serial();
        const u64 bytes = std::min<u64>(size ? size : b.size - offset, DK_UNIFORM_BUF_MAX_SIZE);
        uniformSlots[slot] = {b.memory.gpu + offset, u32(bytes)};
        bindingsDirty = true;
    }

    void Deko3dCommandBuffer::bind_storage_buffer(u32 slot, rhi::BufferId id, std::uint64_t offset, std::uint64_t size)
    {
        if (slot >= storageSlots.size())
            return;
        GpuBuffer& b = dev.buffer(id);
        b.lastUse = dev.frame_serial();
        storageSlots[slot] = {b.memory.gpu + offset, u32(size ? size : b.size - offset)};
        bindingsDirty = true;
    }

    void Deko3dCommandBuffer::bind_texture(u32 slot, rhi::TextureId texture, rhi::SamplerId sampler, u32)
    {
        if (slot >= textureSlots.size())
            return;
        const GpuTexture& t = dev.texture(texture);
        const GpuSampler* s = dev.sampler(sampler);
        textureSlots[slot] = {t.descriptor, s ? s->descriptor : 0, t.type};
        bindingsDirty = true;
    }

    // every sampler comes along with its texture
    void Deko3dCommandBuffer::bind_sampler(u32, rhi::SamplerId) {}

    void Deko3dCommandBuffer::bind_storage_image(u32 slot, rhi::TextureId texture, Access)
    {
        if (slot >= imageSlots.size())
            return;
        imageSlots[slot] = dev.texture(texture).storageDescriptor;
        bindingsDirty = true;
    }

    void Deko3dCommandBuffer::set_vertex_buffer(rhi::BufferId id, std::uint64_t offset)
    {
        vertexBuffer = {DK_GPU_ADDR_INVALID, 0};
        if (id)
        {
            GpuBuffer& b = dev.buffer(id);
            b.lastUse = dev.frame_serial();
            vertexBuffer = {b.memory.gpu + offset, u32(b.size - offset)};
        }
        vertexDirty = true;
    }

    void Deko3dCommandBuffer::set_index_buffer(rhi::BufferId id, rhi::IndexType type)
    {
        indexBuffer = DK_GPU_ADDR_INVALID;
        if (id)
        {
            GpuBuffer& b = dev.buffer(id);
            b.lastUse = dev.frame_serial();
            indexBuffer = b.memory.gpu;
        }
        indexFormat = type == rhi::IndexType::U16 ? DkIdxFormat_Uint16 : DkIdxFormat_Uint32;
        indexDirty = true;
    }

    void Deko3dCommandBuffer::set_viewport(int x, int y, int width, int height)
    {
        const DkViewport viewport{float(x), float(y), float(width), float(height), 0.0f, 1.0f};
        dkCmdBufSetViewports(cmd, 0, &viewport, 1);
    }

    void Deko3dCommandBuffer::set_scissor(bool enabled, int x, int y, int width, int height)
    {
        DkScissor scissor{0, 0, passWidth, passHeight};
        if (enabled)
        {
            const int left = std::clamp(x, 0, int(passWidth)), bottom = std::clamp(y, 0, int(passHeight));
            const int right = std::clamp(x + width, left, int(passWidth));
            const int top = std::clamp(y + height, bottom, int(passHeight));
            scissor = {u32(left), u32(bottom), u32(right - left), u32(top - bottom)};
        }
        dkCmdBufSetScissors(cmd, 0, &scissor, 1);
    }

    void Deko3dCommandBuffer::apply_bindings(const std::vector<rhi::ShaderBinding>& bindings, DkStage first,
                                             DkStage last)
    {
        const DkBufExtents nothing{dev.empty_buffer(), DK_UNIFORM_BUF_MAX_SIZE};
        for (const rhi::ShaderBinding& b : bindings)
        {
            DkBufExtents extents = nothing;
            DkResHandle handle = 0;
            switch (b.kind)
            {
                case rhi::BindingKind::UniformBuffer:
                    if (b.slot >= uniformSlots.size())
                        continue;
                    if (uniformSlots[b.slot].addr != DK_GPU_ADDR_INVALID)
                        extents = uniformSlots[b.slot];
                    break;
                case rhi::BindingKind::StorageBuffer:
                    if (b.slot >= storageSlots.size())
                        continue;
                    if (storageSlots[b.slot].addr != DK_GPU_ADDR_INVALID)
                        extents = storageSlots[b.slot];
                    break;
                case rhi::BindingKind::Texture:
                {
                    if (b.slot >= textureSlots.size())
                        continue;
                    const TextureSlot& t = textureSlots[b.slot];
                    const bool usable = t.image != no_descriptor && t.type == b.textureType;
                    handle = dkMakeTextureHandle(usable ? t.image : dev.empty_image(b.textureType), t.sampler);
                    break;
                }
                case rhi::BindingKind::StorageImage:
                    if (b.slot >= imageSlots.size())
                        continue;
                    handle = dkMakeImageHandle(imageSlots[b.slot] != no_descriptor ? imageSlots[b.slot]
                                                                                   : dev.empty_storage_image());
                    break;
                case rhi::BindingKind::Sampler:
                    continue;
            }

            for (const DkStage stage : {first, last})
            {
                BoundStage& now = bound[stage];
                if (b.kind == rhi::BindingKind::UniformBuffer && !same(now.uniforms[b.slot], extents))
                {
                    now.uniforms[b.slot] = extents;
                    dkCmdBufBindUniformBuffers(cmd, stage, b.slot, &extents, 1);
                }
                else if (b.kind == rhi::BindingKind::StorageBuffer && !same(now.storage[b.slot], extents))
                {
                    now.storage[b.slot] = extents;
                    dkCmdBufBindStorageBuffers(cmd, stage, b.slot, &extents, 1);
                }
                else if (b.kind == rhi::BindingKind::Texture && now.textures[b.slot] != handle)
                {
                    now.textures[b.slot] = handle;
                    dkCmdBufBindTextures(cmd, stage, b.slot, &handle, 1);
                }
                else if (b.kind == rhi::BindingKind::StorageImage && now.images[b.slot] != handle)
                {
                    now.images[b.slot] = handle;
                    dkCmdBufBindImages(cmd, stage, b.slot, &handle, 1);
                }
            }
        }
    }

    bool Deko3dCommandBuffer::prepare_draw()
    {
        const GpuPipeline* p = dev.pipeline(pipeline);
        if (!inRenderPass || !p || (p->stride > 0 && vertexBuffer.addr == DK_GPU_ADDR_INVALID))
            return false;
        prepare_work();

        if (pipelineDirty)
        {
            const DkShader* stages[2] = {&p->code->stages[0], &p->code->stages[1]};
            dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, stages, p->code->count);
            dkCmdBufBindRasterizerState(cmd, &p->raster);
            if (p->raster.depthBiasEnableMask)
                dkCmdBufSetDepthBias(cmd, p->biasConstant, 0.0f, p->biasSlope);
            DkMultisampleState samples;
            dkMultisampleStateDefaults(&samples);
            dkCmdBufBindMultisampleState(cmd, &samples);
            dkCmdBufBindColorState(cmd, &p->color);
            DkColorWriteState writes;
            dkColorWriteStateDefaults(&writes);
            if (p->code->count == 1)
                writes.masks = 0; // depth only
            dkCmdBufBindColorWriteState(cmd, &writes);
            dkCmdBufBindBlendStates(cmd, 0, p->blend.data(), u32(p->blend.size()));

            DkDepthStencilState depth = p->depth;
            if (!passHasDepth)
                depth.depthTestEnable = depth.depthWriteEnable = false;
            dkCmdBufBindDepthStencilState(cmd, &depth);

            dkCmdBufBindVtxAttribState(cmd, p->attributes.data(), p->attributeCount);
            const DkVtxBufferState buffers[2] = {{p->stride, 0}, {0, 0}};
            dkCmdBufBindVtxBufferState(cmd, buffers, 2);
            pipelineDirty = false;
            vertexDirty = true;
        }
        if (vertexDirty)
        {
            const DkBufExtents constant{dev.empty_attribute(), 16};
            const DkBufExtents buffers[2] = {vertexBuffer.addr == DK_GPU_ADDR_INVALID ? constant : vertexBuffer,
                                             constant};
            dkCmdBufBindVtxBuffers(cmd, 0, buffers, 2);
            vertexDirty = false;
        }
        if (bindingsDirty)
        {
            apply_bindings(p->code->bindings, DkStage_Vertex, DkStage_Fragment);
            bindingsDirty = false;
        }
        return true;
    }

    void Deko3dCommandBuffer::draw(u32 vertexCount, u32 instanceCount, u32 firstVertex)
    {
        if (vertexCount && instanceCount && prepare_draw())
            dkCmdBufDraw(cmd, DkPrimitive_Triangles, vertexCount, instanceCount, firstVertex, 0);
    }

    void Deko3dCommandBuffer::draw_indexed(u32 indexCount, u32 instanceCount, u32 firstIndex, int baseVertex)
    {
        if (!indexCount || !instanceCount || indexBuffer == DK_GPU_ADDR_INVALID || !prepare_draw())
            return;
        if (indexDirty)
            dkCmdBufBindIdxBuffer(cmd, indexFormat, indexBuffer);
        indexDirty = false;
        dkCmdBufDrawIndexed(cmd, DkPrimitive_Triangles, indexCount, instanceCount, firstIndex, baseVertex, 0);
    }

    void Deko3dCommandBuffer::dispatch(u32 x, u32 y, u32 z)
    {
        const GpuComputePipeline* p = dev.compute_pipeline(computePipeline);
        if (!p || !x || !y || !z)
            return;
        prepare_work();

        const DkShader* shader = &p->code->stages[0];
        dkCmdBufBindShaders(cmd, DkStageFlag_Compute, &shader, 1);
        apply_bindings(p->code->bindings, DkStage_Compute, DkStage_Compute);

        // the graphics stages have their own tables and still need this
        bindingsDirty = true;
        dkCmdBufDispatchCompute(cmd, x, y, z);
    }

    void Deko3dCommandBuffer::barrier(rhi::Barrier scopes)
    {
        if (scopes == rhi::Barrier::None)
            return;
        const bool full = scopes == rhi::Barrier::All || rhi::has_flag(scopes, rhi::Barrier::Vertex) ||
                          rhi::has_flag(scopes, rhi::Barrier::Index) || rhi::has_flag(scopes, rhi::Barrier::Host);
        fullBarriers += full;
        dkCmdBufBarrier(cmd, full ? DkBarrier_Full : DkBarrier_Primitives,
                        DkInvalidateFlags_Image | DkInvalidateFlags_Shader | (full ? DkInvalidateFlags_L2Cache : 0));
    }

    void Deko3dCommandBuffer::copy_buffer(rhi::BufferId src, std::uint64_t srcOffset, rhi::BufferId dst,
                                          std::uint64_t dstOffset, std::uint64_t size)
    {
        copy_outside_pass("buffer copy");
        if (size == 0)
            return;
        GpuBuffer& from = dev.buffer(src);
        GpuBuffer& to = dev.buffer(dst);
        from.lastUse = to.lastUse = dev.frame_serial();
        copy_memory(from.memory.gpu + srcOffset, to.memory.gpu + dstOffset, size, true);
    }

    void Deko3dCommandBuffer::fill_buffer(rhi::BufferId buffer, std::uint64_t offset, std::uint64_t size, u8 value)
    {
        copy_outside_pass("buffer fill");
        if (size == 0)
            return;

        // one small block copied over and over
        constexpr u64 block = 1u << 20;
        const Allocation from = dev.staging(std::min(size, block));
        std::memset(from.cpu, value, std::min(size, block));
        GpuBuffer& b = dev.buffer(buffer);
        b.lastUse = dev.frame_serial();
        for (u64 done = 0; done < size; done += block)
            copy_memory(from.gpu, b.memory.gpu + offset + done, std::min(size - done, block), done == 0);
    }

    void Deko3dCommandBuffer::copy_texture(const rhi::TextureRegion& src, const rhi::TextureRegion& dst)
    {
        copy_outside_pass("texture copy");
        prepare_copy(true);
        const GpuTexture& s = dev.texture(src.texture);
        const GpuTexture& d = dev.texture(dst.texture);
        const DkImageView from = slice_view(s, src.mip, src.slice), to = slice_view(d, dst.mip, dst.slice);
        const DkImageRect fromRect = region_rect(s, src);
        DkImageRect toRect = fromRect;
        toRect.x = dst.x;
        toRect.y = dst.y;
        dkCmdBufCopyImage(cmd, &from, &fromRect, &to, &toRect, 0);
    }

    void Deko3dCommandBuffer::blit_texture(const rhi::TextureRegion& src, const rhi::TextureRegion& dst,
                                           rhi::Filter filter)
    {
        copy_outside_pass("texture blit");
        const GpuTexture& s = dev.texture(src.texture);
        const GpuTexture& d = dev.texture(dst.texture);
        const DkImageRect fromRect = region_rect(s, src), toRect = region_rect(d, dst);
        if (s.format == d.format && !s.swapchain && !d.swapchain && fromRect.width == toRect.width &&
            fromRect.height == toRect.height)
        {
            copy_texture(src, dst);
            return;
        }

        prepare_copy(true);
        DkImageView from = slice_view(s, src.mip, src.slice), to = slice_view(d, dst.mip, dst.slice);
        from.format = plain_format(s.format);
        to.format = plain_format(d.format);
        const bool linear = filter == rhi::Filter::Linear && !is_depth_format(s.format);
        dkCmdBufBlitImage(cmd, &from, &fromRect, &to, &toRect,
                          linear ? DkBlitFlag_FilterLinear : DkBlitFlag_FilterNearest, 0);
    }

    void Deko3dCommandBuffer::copy_texture_to_buffer(const rhi::TextureRegion& src, rhi::BufferId dst,
                                                     std::uint64_t dstOffset)
    {
        copy_outside_pass("texture read");
        GpuBuffer& b = dev.buffer(dst);
        b.lastUse = dev.frame_serial();
        download(dev.texture(src.texture), src, b.memory.gpu + dstOffset);
    }

    void Deko3dCommandBuffer::generate_mipmaps(rhi::TextureId texture)
    {
        copy_outside_pass("mipmaps");
        const GpuTexture& t = dev.texture(texture);
        if (is_compressed(t.format) || is_depth_format(t.format))
            return;
        for (u32 mip = 1; mip < t.mips; ++mip)
        {
            prepare_copy(true);
            for (u32 slice = 0; slice < t.layers; ++slice)
            {
                const DkImageView from = slice_view(t, mip - 1, slice), to = slice_view(t, mip, slice);
                const DkImageRect fromRect = region_rect(t, {.mip = mip - 1}), toRect = region_rect(t, {.mip = mip});
                dkCmdBufBlitImage(cmd, &from, &fromRect, &to, &toRect, DkBlitFlag_FilterLinear, 0);
            }
        }
    }

    void Deko3dCommandBuffer::write_timestamp(u32 query)
    {
        if (const DkGpuAddr address = dev.timestamp_address(query); address != DK_GPU_ADDR_INVALID)
            dkCmdBufReportCounter(cmd, DkCounter_Timestamp, address);
    }
}
