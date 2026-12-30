#include "graphics/dk/dk_device.hpp"

#include "io/logger.hpp"

#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <switch.h>

namespace graphics::dk
{
    namespace
    {
        // the console can start on the next instruction before a load has read both halves of its address
        void finish_loads(std::span<byte> code)
        {
            constexpr size_t start = 0x80, group = 32; // three instructions share the word in front of them
            const auto word = [&](size_t at) -> u64
            {
                u64 value = 0;
                std::memcpy(&value, code.data() + at, sizeof(value));
                return value;
            };
            const size_t count = code.size() > start ? (code.size() - start) / group * 3 : 0;
            for (size_t i = 0; i + 1 < count; ++i)
            {
                const u64 load = word(start + i / 3 * group + 8 + i % 3 * 8);
                if (load >> 51 != 0xeed0 >> 3 || !(load >> 45 & 1))
                    continue;

                const size_t at = start + i / 3 * group, nextAt = start + (i + 1) / 3 * group;
                const size_t shift = i % 3 * 21, nextShift = (i + 1) % 3 * 21;
                u64 timing = word(at);

                // a wait only works two steps after it was asked for
                if ((timing >> shift & 15) < 2)
                    timing = (timing & ~(u64(15) << shift)) | u64(2) << shift;
                std::memcpy(code.data() + at, &timing, sizeof(timing));

                u64 next = word(nextAt);
                for (const u64 barrier : {timing >> (shift + 5) & 7, timing >> (shift + 8) & 7})
                    if (barrier < 6)
                        next |= u64(1) << (nextShift + 11 + barrier);
                std::memcpy(code.data() + nextAt, &next, sizeof(next));
            }
        }

        constexpr u32 image_descriptor_count = 16384;
        constexpr u32 sampler_descriptor_count = 1024;
        constexpr u32 timestamp_count = 4096;
        constexpr u32 timestamp_size = 16;
        constexpr u32 command_chunk = 1u << 20;
        constexpr u64 transient_chunk = 4u << 20;
        constexpr u64 staging_limit = 48u << 20; // a loading screen would fill the memory with uploads otherwise
        constexpr u32 dksh_magic = 0x48534B44;

        struct DkshHeader
        {
            u32 magic, headerSize, controlSize, codeSize, programsOffset, programCount;
        };

        void on_debug(void*, const char* context, DkResult result, const char* message)
        {
            const std::string text = std::string("[deko3d] ") + (context ? context : "?") + ": " +
                                     (message ? message : "") + " (" + std::to_string(int(result)) + ")";
            if (result == DkResult_Success)
            {
                LOG(Warn) << text;
                return;
            }

            // deko3d stops the program once this returns
            LOG(Error) << text;
            throw std::runtime_error(text);
        }

        DkImageType image_type(rhi::TextureType type)
        {
            switch (type)
            {
                case rhi::TextureType::Cube:
                    return DkImageType_Cubemap;
                case rhi::TextureType::Tex2DArray:
                    return DkImageType_2DArray;
                default:
                    return DkImageType_2D;
            }
        }

        DkWrapMode wrap_mode(rhi::Wrap wrap)
        {
            switch (wrap)
            {
                case rhi::Wrap::Repeat:
                    return DkWrapMode_Repeat;
                case rhi::Wrap::Mirror:
                    return DkWrapMode_MirroredRepeat;
                case rhi::Wrap::Clamp:
                    return DkWrapMode_ClampToEdge;
            }
            return DkWrapMode_ClampToEdge;
        }

        DkCompareOp compare_op(rhi::CompareOp op)
        {
            switch (op)
            {
                case rhi::CompareOp::Never:
                    return DkCompareOp_Never;
                case rhi::CompareOp::Less:
                    return DkCompareOp_Less;
                case rhi::CompareOp::LessEqual:
                    return DkCompareOp_Lequal;
                case rhi::CompareOp::Equal:
                    return DkCompareOp_Equal;
                case rhi::CompareOp::Greater:
                    return DkCompareOp_Greater;
                case rhi::CompareOp::Always:
                    return DkCompareOp_Always;
            }
            return DkCompareOp_Always;
        }

        DkBlendFactor blend_factor(BlendFactor f)
        {
            switch (f)
            {
                case BlendFactor::Zero:
                    return DkBlendFactor_Zero;
                case BlendFactor::One:
                    return DkBlendFactor_One;
                case BlendFactor::DstColor:
                    return DkBlendFactor_DstColor;
                case BlendFactor::InvDstColor:
                    return DkBlendFactor_InvDstColor;
                case BlendFactor::SrcAlpha:
                    return DkBlendFactor_SrcAlpha;
                case BlendFactor::InvSrcAlpha:
                    return DkBlendFactor_InvSrcAlpha;
                case BlendFactor::DstAlpha:
                    return DkBlendFactor_DstAlpha;
                case BlendFactor::InvDstAlpha:
                    return DkBlendFactor_InvDstAlpha;
                case BlendFactor::SrcColor:
                    return DkBlendFactor_SrcColor;
                case BlendFactor::InvSrcColor:
                    return DkBlendFactor_InvSrcColor;
            }
            return DkBlendFactor_One;
        }

        DkBlendOp blend_op(BlendOp op)
        {
            switch (op)
            {
                case BlendOp::Add:
                    return DkBlendOp_Add;
                case BlendOp::Subtract:
                    return DkBlendOp_Sub;
                case BlendOp::ReverseSubtract:
                    return DkBlendOp_RevSub;
                case BlendOp::Min:
                    return DkBlendOp_Min;
                case BlendOp::Max:
                    return DkBlendOp_Max;
            }
            return DkBlendOp_Add;
        }

        DkVtxAttribState attribute_state(const rhi::VertexAttribute& a)
        {
            DkVtxAttribState s{};
            s.bufferId = 0;
            s.offset = a.offset;
            switch (a.format)
            {
                case rhi::VertexAttribFormat::Float2:
                    s.size = DkVtxAttribSize_2x32;
                    s.type = DkVtxAttribType_Float;
                    break;
                case rhi::VertexAttribFormat::Float3:
                    s.size = DkVtxAttribSize_3x32;
                    s.type = DkVtxAttribType_Float;
                    break;
                case rhi::VertexAttribFormat::Float4:
                    s.size = DkVtxAttribSize_4x32;
                    s.type = DkVtxAttribType_Float;
                    break;
                case rhi::VertexAttribFormat::UShort4:
                    s.size = DkVtxAttribSize_4x16;
                    s.type = DkVtxAttribType_Uint;
                    break;
                case rhi::VertexAttribFormat::UByte4Norm:
                    s.size = DkVtxAttribSize_4x8;
                    s.type = DkVtxAttribType_Unorm;
                    break;
            }
            return s;
        }

        constexpr bool is_rgb8(PixelFormat f) { return f == PixelFormat::RGB8 || f == PixelFormat::RGB8Srgb; }
    }

    DkImageFormat native_format(PixelFormat f)
    {
        switch (f)
        {
            case PixelFormat::None:
                return DkImageFormat_None;
            case PixelFormat::R8:
                return DkImageFormat_R8_Unorm;
            case PixelFormat::RG8:
                return DkImageFormat_RG8_Unorm;
            case PixelFormat::RGB8:
            case PixelFormat::RGBA8:
                return DkImageFormat_RGBA8_Unorm;
            case PixelFormat::RGB8Srgb:
            case PixelFormat::RGBA8Srgb:
                return DkImageFormat_RGBA8_Unorm_sRGB;
            case PixelFormat::BGRA8:
                return DkImageFormat_BGRA8_Unorm;
            case PixelFormat::BGRA8Srgb:
                return DkImageFormat_BGRA8_Unorm_sRGB;
            case PixelFormat::RGBA16F:
                return DkImageFormat_RGBA16_Float;
            case PixelFormat::RGBA32F:
                return DkImageFormat_RGBA32_Float;
            case PixelFormat::RG32F:
                return DkImageFormat_RG32_Float;
            case PixelFormat::R32Uint:
                return DkImageFormat_R32_Uint;
            case PixelFormat::Depth32F:
                return DkImageFormat_ZF32;
            case PixelFormat::Depth24Stencil8:
                return DkImageFormat_Z24S8;
            case PixelFormat::Depth32FStencil8:
                return DkImageFormat_ZF32_X24S8;
            case PixelFormat::BC1:
                return DkImageFormat_RGBA_BC1;
            case PixelFormat::BC1Srgb:
                return DkImageFormat_RGBA_BC1_sRGB;
            case PixelFormat::BC2:
                return DkImageFormat_RGBA_BC2;
            case PixelFormat::BC2Srgb:
                return DkImageFormat_RGBA_BC2_sRGB;
            case PixelFormat::BC3:
                return DkImageFormat_RGBA_BC3;
            case PixelFormat::BC3Srgb:
                return DkImageFormat_RGBA_BC3_sRGB;
            case PixelFormat::BC4:
                return DkImageFormat_R_BC4_Unorm;
            case PixelFormat::BC5:
                return DkImageFormat_RG_BC5_Unorm;
        }
        return DkImageFormat_None;
    }

    u32 native_pixel_size(PixelFormat f) { return is_rgb8(f) ? 4 : pixel_size(f); }

    Deko3dDevice::Deko3dDevice(const rhi::DeviceDesc& desc) : vsync(desc.vsync)
    {
        DkDeviceMaker deviceMaker;
        dkDeviceMakerDefaults(&deviceMaker);
        deviceMaker.cbDebug = on_debug;

        // the same corners and depth range as OpenGL so the shaders need no changes
        deviceMaker.flags = DkDeviceFlags_DepthMinusOneToOne | DkDeviceFlags_OriginLowerLeft;
        device = dkDeviceCreate(&deviceMaker);
        if (!device)
            throw std::runtime_error("[deko3d] couldn't open the GPU");

        DkQueueMaker queueMaker;
        dkQueueMakerDefaults(&queueMaker, device);
        queueMaker.commandMemorySize = 4 * DK_QUEUE_MIN_CMDMEM_SIZE;
        queueMaker.flushThreshold = queueMaker.commandMemorySize / 8;
        queueMaker.perWarpScratchMemorySize = 32 * DK_PER_WARP_SCRATCH_MEM_ALIGNMENT; // long converted shaders spill
        queue = dkQueueCreate(&queueMaker);

        imageHeap = std::make_unique<Heap>(
            device, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image | DkMemBlockFlags_ZeroFillInit, 16u << 20);
        dataHeap = std::make_unique<Heap>(
            device, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_ZeroFillInit, 8u << 20);
        codeHeap = std::make_unique<Heap>(
            device, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code, 2u << 20,
            DK_SHADER_CODE_UNUSABLE_SIZE);
        commandHeap =
            std::make_unique<Heap>(device, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, 4 * command_chunk);

        deviceCaps.name = "Tegra X1";
        deviceCaps.backendName = "deko3d";
        deviceCaps.uniformAlignment = DK_UNIFORM_BUF_ALIGNMENT;
        deviceCaps.storageAlignment = 256;
        deviceCaps.maxStorageBuffers = DK_NUM_STORAGE_BUFS;
        deviceCaps.maxSamplersPerStage = DK_NUM_TEXTURE_BINDINGS;
        deviceCaps.unifiedMemory = true;
        deviceCaps.timestamps = true;

        // descriptors live in two tables for the whole run
        imageDescriptors = dataHeap->allocate(image_descriptor_count * sizeof(DkImageDescriptor), 256);
        samplerDescriptors = dataHeap->allocate(sampler_descriptor_count * sizeof(DkSamplerDescriptor), 256);
        for (u32 i = image_descriptor_count; i-- > 0;)
            freeImageDescriptors.push_back(i);
        for (u32 i = sampler_descriptor_count; i-- > 0;)
            freeSamplerDescriptors.push_back(i);

        timestamps = dataHeap->allocate(timestamp_count * timestamp_size, 256);
        for (u32 i = timestamp_count; i-- > 1;)
            freeTimestamps.push_back(i);

        emptyBuffer = dataHeap->allocate(DK_UNIFORM_BUF_MAX_SIZE + 16, DK_UNIFORM_BUF_ALIGNMENT);
        std::memset(emptyBuffer.cpu, 0, emptyBuffer.size);
        const float attribute[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        std::memcpy(emptyBuffer.cpu + DK_UNIFORM_BUF_MAX_SIZE, attribute, sizeof(attribute));

        DkCmdBufMaker listMaker;
        dkCmdBufMakerDefaults(&listMaker, device);
        listMaker.userData = this;
        listMaker.cbAddMem = add_command_memory;
        list = dkCmdBufCreate(&listMaker);

        frames.resize(std::max<u32>(desc.framesInFlight, 1));
        restart_commands();

        // what a shader sees when nothing was bound, and slot 0 has to be a real sampler
        add_sampler({.u = rhi::Wrap::Clamp, .v = rhi::Wrap::Clamp, .w = rhi::Wrap::Clamp});
        for (const rhi::TextureType type :
             {rhi::TextureType::Tex2D, rhi::TextureType::Cube, rhi::TextureType::Tex2DArray})
        {
            rhi::TextureDesc d;
            d.type = type;
            if (type == rhi::TextureType::Tex2D)
                d.usage = d.usage | rhi::TextureUsage::Storage;
            const rhi::TextureId id = create_texture(d);
            const byte black[4]{};
            for (u32 slice = 0; slice < textures.at(id).layers; ++slice)
                upload_texture(id, slice, 0, black);
            emptyImages[size_t(type)] = textures.at(id).descriptor;
            if (type == rhi::TextureType::Tex2D)
                emptyStorageImage = textures.at(id).storageDescriptor;
        }

        if (!desc.headless)
        {
            const bool docked = appletGetOperationMode() == AppletOperationMode_Console;
            create_swapchain(docked ? 1920 : 1280, docked ? 1080 : 720);
        }
    }

    Deko3dDevice::~Deko3dDevice()
    {
        dkQueueWaitIdle(queue);
        collect(UINT64_MAX);
        destroy_swapchain();

        // the heaps own the memory so the pools have nothing to give back
        dkCmdBufDestroy(list);
        dkQueueDestroy(queue);
        commandHeap.reset();
        codeHeap.reset();
        dataHeap.reset();
        imageHeap.reset();
        dkDeviceDestroy(device);
    }

    void Deko3dDevice::add_command_memory(void* self, DkCmdBuf cmdbuf, size_t minimum)
    {
        Deko3dDevice& dev = *static_cast<Deko3dDevice*>(self);
        Frame& frame = dev.frames[dev.frameIndex];
        while (frame.commandUsed < frame.commandMemory.size() && frame.commandMemory[frame.commandUsed].size < minimum)
            ++frame.commandUsed;
        if (frame.commandUsed == frame.commandMemory.size())
            frame.commandMemory.push_back(
                dev.commandHeap->allocate(std::max<u64>(align_up(minimum, 4096), command_chunk), 4096));

        const Allocation& chunk = frame.commandMemory[frame.commandUsed++];
        dkCmdBufAddMemory(cmdbuf, chunk.block, chunk.offset, chunk.size);
    }

    // only once the GPU is done with everything this frame recorded before
    void Deko3dDevice::restart_commands()
    {
        frames[frameIndex].commandUsed = 0;
        dkCmdBufClear(list);
        add_command_memory(this, list, command_chunk);
        cmd.start(list);
    }

    void Deko3dDevice::commit()
    {
        if (cmd.in_render_pass())
            throw std::runtime_error("[deko3d] submit inside a render pass");
        if (const DkCmdList commands = dkCmdBufFinishList(list))
            dkQueueSubmitCommands(queue, commands);
        check_queue();
    }

    void Deko3dDevice::check_queue() const
    {
        if (dkQueueIsInErrorState(queue))
            throw std::runtime_error("[deko3d] the GPU stopped on an error");
    }

    void Deko3dDevice::commit_and_wait()
    {
        commit();
        dkQueueWaitIdle(queue);
        completed = std::max(completed, serial - 1);
        collect(UINT64_MAX);
        restart_commands();
    }

    void Deko3dDevice::submit()
    {
        commit();
        dkQueueFlush(queue);
        cmd.start(list);
    }

    void Deko3dDevice::wait_idle() { commit_and_wait(); }

    void Deko3dDevice::present()
    {
        commit();
        Frame& frame = frames[frameIndex];
        dkQueueSignalFence(queue, &frame.fence, true);
        if (acquired >= 0)
            dkQueuePresentImage(queue, swapchain, acquired);
        else
            dkQueueFlush(queue);
        acquired = -1;
        frame.serial = serial++;

        frameIndex = (frameIndex + 1) % frames.size();
        begin_frame();
    }

    void Deko3dDevice::begin_frame()
    {
        Frame& frame = frames[frameIndex];
        if (frame.serial)
        {
            if (dkFenceWait(&frame.fence, -1) != DkResult_Success)
                throw std::runtime_error("[deko3d] the GPU never finished a frame");
            completed = std::max(completed, frame.serial);
            frame.serial = 0;
        }
        collect(completed);
        stagingPending = 0;

        // one chunk that fits it all next time
        if (frame.chunks.size() > 1)
        {
            u64 total = 0;
            for (const TransientChunk& c : frame.chunks)
            {
                total += c.capacity;
                GpuBuffer old;
                if (buffers.remove(c.buffer, old))
                    dataHeap->free(old.memory);
            }
            frame.chunks.clear();
            add_chunk(frame, total);
        }
        for (TransientChunk& c : frame.chunks)
            c.used = 0;

        restart_commands();
        cmd.reset_slots();
    }

    std::uint64_t Deko3dDevice::completed_serial()
    {
        for (Frame& frame : frames)
            if (frame.serial > completed && dkFenceWait(&frame.fence, 0) == DkResult_Success)
                completed = frame.serial;
        return completed;
    }

    void Deko3dDevice::retire(std::function<void()> release) { retired.push_back({serial, std::move(release)}); }

    void Deko3dDevice::collect(u64 finished)
    {
        size_t kept = 0;
        for (size_t i = 0; i < retired.size(); ++i)
        {
            if (retired[i].serial <= finished)
                retired[i].release();
            else if (kept != i)
                retired[kept++] = std::move(retired[i]);
            else
                ++kept;
        }
        retired.resize(kept);
        if (finished == UINT64_MAX)
            stagingPending = 0;
    }

    Allocation Deko3dDevice::staging(u64 bytes)
    {
        if (stagingPending + bytes > staging_limit && stagingPending > 0 && !cmd.in_render_pass())
            commit_and_wait();

        stagingPending += bytes;
        const Allocation memory = dataHeap->allocate(bytes, 256);
        retire([this, memory] { dataHeap->free(memory); });
        return memory;
    }

    rhi::BufferId Deko3dDevice::create_buffer(const rhi::BufferDesc& desc, std::span<const byte> initialData)
    {
        GpuBuffer b;
        b.size = std::max<u64>(desc.size, 1);
        b.hint = desc.memory;
        b.memory = dataHeap->allocate(b.size, 256);

        const size_t given = std::min<size_t>(initialData.size(), b.size);
        if (given)
            std::memcpy(b.memory.cpu, initialData.data(), given);
        std::memset(b.memory.cpu + given, 0, b.memory.size - given);
        return buffers.add(std::move(b));
    }

    void Deko3dDevice::destroy(rhi::BufferId id)
    {
        GpuBuffer b;
        if (buffers.remove(id, b))
            retire([this, memory = b.memory] { dataHeap->free(memory); });
    }

    void Deko3dDevice::update_buffer(rhi::BufferId id, std::uint64_t offset, std::span<const byte> data)
    {
        GpuBuffer& b = buffers.at(id);
        if (offset + data.size() > b.size)
            throw std::runtime_error("buffer update out of range");
        if (data.empty())
            return;

        // the GPU isnt looking at it so write straight in
        if (b.hint != rhi::MemoryHint::GpuOnly || b.lastUse == 0 ||
            (b.lastUse < serial && b.lastUse <= completed_serial()))
        {
            std::memcpy(b.memory.cpu + offset, data.data(), data.size());
            return;
        }

        const Allocation from = staging(data.size());
        std::memcpy(from.cpu, data.data(), data.size());
        cmd.copy_memory(from.gpu, b.memory.gpu + offset, data.size(), true);
        b.lastUse = serial;
    }

    void Deko3dDevice::read_buffer(rhi::BufferId id, std::uint64_t offset, std::span<byte> out)
    {
        GpuBuffer& b = buffers.at(id);
        if (offset + out.size() > b.size)
            throw std::runtime_error("buffer read out of range");
        if (b.lastUse && (b.lastUse >= serial || completed_serial() < b.lastUse))
            commit_and_wait();
        std::memcpy(out.data(), b.memory.cpu + offset, out.size());
    }

    const byte* Deko3dDevice::mapped(rhi::BufferId id)
    {
        const GpuBuffer* b = buffers.get(id);
        return b && b->hint != rhi::MemoryHint::GpuOnly ? b->memory.cpu : nullptr;
    }

    u32 Deko3dDevice::take_image_descriptor()
    {
        if (freeImageDescriptors.empty())
            throw std::runtime_error("[deko3d] too many textures");
        const u32 index = freeImageDescriptors.back();
        freeImageDescriptors.pop_back();
        return index;
    }

    rhi::TextureId Deko3dDevice::create_texture(const rhi::TextureDesc& desc)
    {
        GpuTexture t;
        t.type = desc.type;
        t.format = desc.format;
        t.native = native_format(desc.format);
        t.width = std::max<u32>(desc.width, 1);
        t.height = std::max<u32>(desc.height, 1);
        t.mips = std::max<u32>(desc.mipLevels, 1);
        t.layers = desc.type == rhi::TextureType::Cube         ? 6
                   : desc.type == rhi::TextureType::Tex2DArray ? std::max<u32>(desc.layers, 1)
                                                               : 1;

        const bool depth = is_depth_format(desc.format);
        const bool storage = rhi::has_flag(desc.usage, rhi::TextureUsage::Storage);
        const bool target = rhi::has_flag(desc.usage, rhi::TextureUsage::RenderTarget);
        DkImageLayoutMaker maker;
        dkImageLayoutMakerDefaults(&maker, device);
        maker.type = image_type(desc.type);
        maker.format = t.native;
        maker.dimensions[0] = t.width;
        maker.dimensions[1] = t.height;
        maker.dimensions[2] = desc.type == rhi::TextureType::Tex2DArray ? t.layers : 0;
        maker.mipLevels = t.mips;

        // the default can be taller than the texture and emulators read those wrong
        const u32 rows = is_compressed(desc.format) ? (t.height + 3) / 4 : t.height;
        u32 tile = DkTileSize_OneGob;
        while (tile < DkTileSize_SixteenGobs && (8u << tile) < rows)
            ++tile;
        maker.tileSize = DkTileSize(tile);
        maker.flags |= DkImageFlags_CustomTileSize;
        if (storage)
            maker.flags |= DkImageFlags_UsageLoadStore;
        if (target)
            maker.flags |= DkImageFlags_UsageRender;
        if (!depth && !is_compressed(desc.format))
            maker.flags |= DkImageFlags_Usage2DEngine;
        if (target && !storage)
            maker.flags |= DkImageFlags_HwCompression;

        DkImageLayout layout;
        dkImageLayoutInitialize(&layout, &maker);
        t.memory = imageHeap->allocate(dkImageLayoutGetSize(&layout), dkImageLayoutGetAlignment(&layout));
        dkImageInitialize(&t.image, &layout, t.memory.block, t.memory.offset);

        // the first four bytes of the swizzle say where each channel comes from
        DkImageView view;
        dkImageViewDefaults(&view, &t.image);
        static constexpr DkImageSwizzle channels[8] = {DkImageSwizzle_Red,   DkImageSwizzle_Green, DkImageSwizzle_Blue,
                                                       DkImageSwizzle_Alpha, DkImageSwizzle_Zero,  DkImageSwizzle_One,
                                                       DkImageSwizzle_One,   DkImageSwizzle_One};
        for (u32 i = 0; i < 4; ++i)
            view.swizzle[i] = channels[(desc.swizzle >> (24 - i * 8)) & 7];

        auto* table = reinterpret_cast<DkImageDescriptor*>(imageDescriptors.cpu);
        DkImageDescriptor descriptor;
        dkImageDescriptorInitialize(&descriptor, &view, false, false);
        t.descriptor = take_image_descriptor();
        std::memcpy(&table[t.descriptor], &descriptor, sizeof(descriptor));
        if (storage)
        {
            // images only ever show the top level
            dkImageViewDefaults(&view, &t.image);
            view.mipLevelCount = 1;
            dkImageDescriptorInitialize(&descriptor, &view, true, false);
            t.storageDescriptor = take_image_descriptor();
            std::memcpy(&table[t.storageDescriptor], &descriptor, sizeof(descriptor));
        }
        return textures.add(std::move(t));
    }

    void Deko3dDevice::release(GpuTexture& t)
    {
        retire(
            [this, memory = t.memory, descriptor = t.descriptor, storage = t.storageDescriptor]
            {
                if (memory)
                    imageHeap->free(memory);
                if (descriptor != no_descriptor)
                    freeImageDescriptors.push_back(descriptor);
                if (storage != no_descriptor)
                    freeImageDescriptors.push_back(storage);
            });
    }

    void Deko3dDevice::destroy(rhi::TextureId id)
    {
        GpuTexture t;
        if (textures.remove(id, t))
            release(t);
    }

    void Deko3dDevice::upload_texture(rhi::TextureId id, u32 slice, u32 mip, std::span<const byte> pixels)
    {
        const GpuTexture& t = textures.at(id);
        const u32 w = std::max<u32>(t.width >> mip, 1), h = std::max<u32>(t.height >> mip, 1);
        const size_t given = image_size(t.format, w, h);
        if (pixels.size() < given)
            throw std::runtime_error("texture upload is smaller than the texture");

        if (!is_rgb8(t.format))
        {
            const Allocation from = staging(given);
            std::memcpy(from.cpu, pixels.data(), given);
            cmd.upload(t, {.texture = id, .mip = mip, .slice = slice}, from.gpu);
            return;
        }

        // there is no three byte format so fill in the alpha
        const Allocation from = staging(size_t(w) * h * 4);
        for (size_t i = 0; i < size_t(w) * h; ++i)
        {
            const byte pixel[4] = {pixels[i * 3], pixels[i * 3 + 1], pixels[i * 3 + 2], 255};
            std::memcpy(from.cpu + i * 4, pixel, 4);
        }
        cmd.upload(t, {.texture = id, .mip = mip, .slice = slice}, from.gpu);
    }

    void Deko3dDevice::read_texture(rhi::TextureId id, u32 slice, u32 mip, std::span<byte> out)
    {
        const GpuTexture& t = textures.at(id);
        const u32 w = std::max<u32>(t.width >> mip, 1), h = std::max<u32>(t.height >> mip, 1);
        const size_t wanted = image_size(t.format, w, h);
        if (out.size() < wanted)
            throw std::runtime_error("texture read into a buffer that is too small");

        const bool rgb = is_rgb8(t.format);
        const Allocation to = dataHeap->allocate(rgb ? size_t(w) * h * 4 : wanted, 256);
        cmd.download(t, {.texture = id, .mip = mip, .slice = slice}, to.gpu);
        commit_and_wait();
        if (rgb)
            for (size_t i = 0; i < size_t(w) * h; ++i)
                std::memcpy(out.data() + i * 3, to.cpu + i * 4, 3);
        else
            std::memcpy(out.data(), to.cpu, wanted);
        dataHeap->free(to);
    }

    u32 Deko3dDevice::add_sampler(const rhi::SamplerDesc& desc)
    {
        if (freeSamplerDescriptors.empty())
            throw std::runtime_error("[deko3d] too many samplers");
        const u32 index = freeSamplerDescriptors.back();
        freeSamplerDescriptors.pop_back();

        DkSampler s;
        dkSamplerDefaults(&s);
        s.minFilter = desc.min == rhi::Filter::Linear ? DkFilter_Linear : DkFilter_Nearest;
        s.magFilter = desc.mag == rhi::Filter::Linear ? DkFilter_Linear : DkFilter_Nearest;
        s.mipFilter = desc.mip == rhi::MipFilter::Linear    ? DkMipFilter_Linear
                      : desc.mip == rhi::MipFilter::Nearest ? DkMipFilter_Nearest
                                                            : DkMipFilter_None;
        s.wrapMode[0] = wrap_mode(desc.u);
        s.wrapMode[1] = wrap_mode(desc.v);
        s.wrapMode[2] = wrap_mode(desc.w);
        DkSamplerDescriptor descriptor;
        dkSamplerDescriptorInitialize(&descriptor, &s);
        std::memcpy(reinterpret_cast<DkSamplerDescriptor*>(samplerDescriptors.cpu) + index, &descriptor,
                    sizeof(descriptor));
        return index;
    }

    rhi::SamplerId Deko3dDevice::create_sampler(const rhi::SamplerDesc& desc)
    {
        return samplers.add({add_sampler(desc)});
    }

    void Deko3dDevice::destroy(rhi::SamplerId id)
    {
        GpuSampler s;
        if (samplers.remove(id, s))
            retire([this, index = s.descriptor] { freeSamplerDescriptors.push_back(index); });
    }

    std::shared_ptr<ShaderCode> Deko3dDevice::load_shader(std::span<const std::span<const byte>> stages, bool compute)
    {
        if (stages.empty() || stages.size() > 2)
            throw std::runtime_error("[deko3d] a shader needs one or two stages");

        // freed through the retired list because the GPU may still be running it
        const std::shared_ptr<ShaderCode> code(new ShaderCode,
                                               [this](ShaderCode* c)
                                               {
                                                   for (const Allocation& memory : c->memory)
                                                       if (codeHeap && memory) // the heap goes first on exit
                                                           codeHeap->free(memory);
                                                   delete c;
                                               });
        code->compute = compute;
        for (const std::span<const byte> file : stages)
        {
            DkshHeader header{};
            if (file.size() >= sizeof(header))
                std::memcpy(&header, file.data(), sizeof(header));
            if (header.magic != dksh_magic || u64(header.controlSize) + header.codeSize > file.size())
                throw std::runtime_error("[deko3d] not a compiled shader");

            Allocation& memory = code->memory[code->count];
            memory = codeHeap->allocate(header.codeSize, DK_SHADER_CODE_ALIGNMENT);
            std::memcpy(memory.cpu, file.data() + header.controlSize, header.codeSize);
            finish_loads(std::span<byte>(memory.cpu, header.codeSize));

            // deko3d reads whole words out of the control part
            std::vector<u64> control((header.controlSize + 7) / 8);
            std::memcpy(control.data(), file.data(), header.controlSize);
            DkShaderMaker maker;
            dkShaderMakerDefaults(&maker, memory.block, memory.offset);
            maker.control = control.data();
            DkShader& shader = code->stages[code->count++];
            dkShaderInitialize(&shader, &maker);
            if (!dkShaderIsValid(&shader))
                throw std::runtime_error("[deko3d] a compiled shader was refused");
        }
        return code;
    }

    rhi::ShaderId Deko3dDevice::create_shader(const rhi::ShaderDesc& desc, rhi::ShaderReflection& reflection)
    {
        const char* label = desc.label ? desc.label : "?";
        if (desc.kind != rhi::ShaderCodeKind::Dksh)
        {
            LOG(Error) << "[deko3d] shader " << label << " isn't compiled for the Switch";
            return {};
        }

        try
        {
            std::vector<std::span<const byte>> stages;
            bool compute = false;
            for (const rhi::ShaderStageCode& s : desc.stages)
            {
                compute |= s.stage == rhi::ShaderStage::Compute;
                stages.emplace_back(reinterpret_cast<const byte*>(s.code.data()), s.code.size());
            }
            GpuShader shader{load_shader(stages, compute)};
            shader.code->bindings = reflection.bindings;
            return shaders.add(std::move(shader));
        }
        catch (const std::exception& e)
        {
            LOG(Error) << "[deko3d] shader " << label << ": " << e.what();
            return {};
        }
    }

    void Deko3dDevice::destroy(rhi::ShaderId id)
    {
        GpuShader s;
        if (shaders.remove(id, s))
            retire([code = std::move(s.code)] {});
    }

    rhi::PipelineId Deko3dDevice::create_pipeline(const rhi::GraphicsPipelineDesc& desc)
    {
        const GpuShader* shader = shaders.get(desc.shader);
        if (!shader || shader->code->compute)
            return {};

        GpuPipeline p;
        p.code = shader->code;
        dkRasterizerStateDefaults(&p.raster);
        p.raster.cullMode = desc.raster.cull == rhi::CullMode::Back    ? DkFace_Back
                            : desc.raster.cull == rhi::CullMode::Front ? DkFace_Front
                                                                       : DkFace_None;
        if (desc.raster.wireframe)
            p.raster.polygonModeFront = p.raster.polygonModeBack = DkPolygonMode_Line;
        if (desc.raster.depthBias)
        {
            p.raster.depthBiasEnableMask = DkPolygonFlag_Fill;
            p.biasConstant = desc.raster.depthBiasConstant;
            p.biasSlope = desc.raster.depthBiasSlope;
        }

        dkColorStateDefaults(&p.color);
        p.color.blendEnableMask = desc.blend.enabled ? 0xFF : 0;
        for (DkBlendState& b : p.blend)
        {
            dkBlendStateDefaults(&b);
            const DkBlendFactor src = blend_factor(desc.blend.src), dst = blend_factor(desc.blend.dst);
            dkBlendStateSetFactors(&b, src, dst, src, dst);
            dkBlendStateSetOps(&b, blend_op(desc.blend.op), blend_op(desc.blend.op));
        }

        const bool depth = desc.depthFormat != PixelFormat::None && desc.depth.test;
        dkDepthStencilStateDefaults(&p.depth);
        p.depth.depthTestEnable = depth;
        p.depth.depthWriteEnable = depth && desc.depth.write;
        p.depth.depthCompareOp = compare_op(desc.depth.compare);

        // inputs the mesh doesnt have read a constant from the second buffer
        p.stride = desc.vertex.stride;
        if (!desc.vertex.attributes.empty())
        {
            p.attributeCount = max_attributes;
            for (DkVtxAttribState& a : p.attributes)
            {
                a.bufferId = 1;
                a.size = DkVtxAttribSize_4x32;
                a.type = DkVtxAttribType_Float;
            }
            for (const rhi::VertexAttribute& a : desc.vertex.attributes)
                if (a.location < max_attributes)
                    p.attributes[a.location] = attribute_state(a);
        }
        return pipelines.add(std::move(p));
    }

    void Deko3dDevice::destroy(rhi::PipelineId id)
    {
        GpuPipeline p;
        if (pipelines.remove(id, p))
            retire([code = std::move(p.code)] {});
    }

    rhi::ComputePipelineId Deko3dDevice::create_pipeline(const rhi::ComputePipelineDesc& desc)
    {
        const GpuShader* shader = shaders.get(desc.shader);
        if (!shader || !shader->code->compute)
            return {};
        return computePipelines.add({shader->code});
    }

    void Deko3dDevice::destroy(rhi::ComputePipelineId id)
    {
        GpuComputePipeline p;
        if (computePipelines.remove(id, p))
            retire([code = std::move(p.code)] {});
    }

    void Deko3dDevice::add_chunk(Frame& frame, u64 bytes)
    {
        const u64 last = frame.chunks.empty() ? 0 : frame.chunks.back().capacity;
        TransientChunk c;
        c.capacity = align_up(std::max({bytes, transient_chunk, last * 2}), DK_MEMBLOCK_ALIGNMENT);
        GpuBuffer b;
        b.size = c.capacity;
        b.hint = rhi::MemoryHint::Upload;
        b.transient = true;
        b.memory = dataHeap->allocate(c.capacity, 256);
        c.cpu = b.memory.cpu;
        c.buffer = buffers.add(std::move(b));
        frame.chunks.push_back(c);
    }

    rhi::TransientAlloc Deko3dDevice::allocate_transient(std::uint64_t bytes, rhi::BufferUsage usage)
    {
        const u64 alignment = rhi::has_flag(usage, rhi::BufferUsage::Vertex) ? 16 : 256;
        Frame& frame = frames[frameIndex];
        if (frame.chunks.empty())
            add_chunk(frame, bytes);
        TransientChunk* c = &frame.chunks.back();
        u64 offset = align_up(c->used, alignment);
        if (offset + bytes > c->capacity)
        {
            add_chunk(frame, bytes);
            c = &frame.chunks.back();
            offset = 0;
        }
        c->used = offset + std::max<u64>(bytes, 1);
        return {c->buffer, offset, c->cpu + offset};
    }

    DkGpuAddr Deko3dDevice::timestamp_address(u32 query) const
    {
        return query > 0 && query < timestamp_count ? timestamps.gpu + u64(query) * timestamp_size
                                                    : DK_GPU_ADDR_INVALID;
    }

    u32 Deko3dDevice::create_timestamp()
    {
        if (freeTimestamps.empty())
            return 0;
        const u32 query = freeTimestamps.back();
        freeTimestamps.pop_back();
        std::memset(timestamps.cpu + size_t(query) * timestamp_size, 0, timestamp_size);
        return query;
    }

    void Deko3dDevice::destroy_timestamp(u32 query)
    {
        if (query > 0 && query < timestamp_count)
            retire([this, query] { freeTimestamps.push_back(query); });
    }

    std::uint64_t Deko3dDevice::memory_used() const
    {
        return imageHeap->reserved() + dataHeap->reserved() + codeHeap->reserved() + commandHeap->reserved();
    }

    bool Deko3dDevice::timestamp_value(u32 query, std::uint64_t& nanoseconds)
    {
        nanoseconds = 0;
        if (query == 0 || query >= timestamp_count)
            return false;

        // the counter comes first and the time after it
        u64 value = 0;
        std::memcpy(&value, timestamps.cpu + size_t(query) * timestamp_size + 8, sizeof(value));
        nanoseconds = dkTimestampToNs(value);
        return value != 0;
    }

    void Deko3dDevice::bind_descriptor_sets(DkCmdBuf target) const
    {
        dkCmdBufBindImageDescriptorSet(target, imageDescriptors.gpu, image_descriptor_count);
        dkCmdBufBindSamplerDescriptorSet(target, samplerDescriptors.gpu, sampler_descriptor_count);
    }

    void Deko3dDevice::create_swapchain(u32 width, u32 height)
    {
        DkImageLayoutMaker maker;
        dkImageLayoutMakerDefaults(&maker, device);
        maker.flags = DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_Usage2DEngine |
                      DkImageFlags_HwCompression;
        maker.format = DkImageFormat_RGBA8_Unorm_sRGB;
        maker.dimensions[0] = width;
        maker.dimensions[1] = height;
        DkImageLayout layout;
        dkImageLayoutInitialize(&layout, &maker);

        std::array<const DkImage*, 3> pointers{};
        for (size_t i = 0; i < swapchainImages.size(); ++i)
        {
            swapchainMemory[i] = imageHeap->allocate(dkImageLayoutGetSize(&layout),
                                                     std::max<u32>(dkImageLayoutGetAlignment(&layout), 4096));
            dkImageInitialize(&swapchainImages[i], &layout, swapchainMemory[i].block, swapchainMemory[i].offset);
            pointers[i] = &swapchainImages[i];

            GpuTexture t;
            t.image = swapchainImages[i];
            t.format = PixelFormat::RGBA8Srgb;
            t.native = maker.format;
            t.width = width;
            t.height = height;
            t.swapchain = true;
            swapchainTextures[i] = textures.add(std::move(t));
        }

        DkSwapchainMaker swapchainMaker;
        dkSwapchainMakerDefaults(&swapchainMaker, device, nwindowGetDefault(), pointers.data(), u32(pointers.size()));
        swapchain = dkSwapchainCreate(&swapchainMaker);
        if (!swapchain)
            throw std::runtime_error("[deko3d] couldn't take over the screen");
        dkSwapchainSetSwapInterval(swapchain, vsync ? 1 : 0);
        swapWidth = width;
        swapHeight = height;
    }

    void Deko3dDevice::destroy_swapchain()
    {
        if (!swapchain)
            return;
        dkSwapchainDestroy(swapchain);
        swapchain = nullptr;
        acquired = -1;
        for (size_t i = 0; i < swapchainImages.size(); ++i)
        {
            GpuTexture t;
            textures.remove(swapchainTextures[i], t);
            imageHeap->free(swapchainMemory[i]);
        }
    }

    void Deko3dDevice::resize(u32 width, u32 height)
    {
        if (!swapchain || width == 0 || height == 0 || (width == swapWidth && height == swapHeight))
            return;
        commit_and_wait();
        destroy_swapchain();
        create_swapchain(width, height);
    }

    rhi::TextureId Deko3dDevice::swapchain_texture()
    {
        if (!swapchain)
            return {};
        if (acquired < 0)
            acquired = dkQueueAcquireImage(queue, swapchain);
        return swapchainTextures[size_t(acquired)];
    }

    std::unique_ptr<rhi::Device> create_device(const rhi::DeviceDesc& desc)
    {
        return std::make_unique<Deko3dDevice>(desc);
    }
}
