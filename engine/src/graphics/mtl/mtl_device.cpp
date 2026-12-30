#include "graphics/mtl/mtl_device.hpp"

#include "core/parallel.hpp"
#include "debug/ui_style.hpp"
#include "graphics/mtl/mtl_imgui.hpp"
#include "io/logger.hpp"

#include <imgui.h>
#include <SDL.h>
#include <SDL_metal.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <format>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace graphics::mtl
{
    namespace
    {
        constexpr std::uint64_t initial_ring_bytes = 4u << 20;

        std::uint64_t align_up(std::uint64_t v, std::uint64_t a) { return a ? (v + a - 1) / a * a : v; }

        std::string ns_string(const NS::String* s) { return s ? std::string(s->utf8String()) : std::string(); }

        const char* rw_tier_name(MTL::ReadWriteTextureTier t)
        {
            switch (t)
            {
                case MTL::ReadWriteTextureTier1:
                    return "tier 1";
                case MTL::ReadWriteTextureTier2:
                    return "tier 2";
                default:
                    return "none";
            }
        }

        const char* arg_tier_name(MTL::ArgumentBuffersTier t)
        {
            return t == MTL::ArgumentBuffersTier2 ? "tier 2" : "tier 1";
        }

        void send_bool(void* object, const char* selector, bool value)
        {
            using Fn = void (*)(void*, SEL, BOOL);
            reinterpret_cast<Fn>(objc_msgSend)(object, sel_registerName(selector), value ? YES : NO);
        }

        void send_uint(void* object, const char* selector, NS::UInteger value)
        {
            using Fn = void (*)(void*, SEL, NS::UInteger);
            reinterpret_cast<Fn>(objc_msgSend)(object, sel_registerName(selector), value);
        }

        const void* data_bytes(NS::Data* data)
        {
            using Fn = const void* (*)(void*, SEL);
            return reinterpret_cast<Fn>(objc_msgSend)(data, sel_registerName("bytes"));
        }

        bool responds(void* object, const char* selector)
        {
            using Fn = BOOL (*)(void*, SEL, SEL);
            return reinterpret_cast<Fn>(objc_msgSend)(object, sel_registerName("respondsToSelector:"),
                                                      sel_registerName(selector));
        }

        constexpr const char* blit_source = R"(
#include <metal_stdlib>
using namespace metal;

struct BlitOut
{
    float4 position [[position]];
    float2 uv;
};

vertex BlitOut blit_vertex(uint vid [[vertex_id]], constant float4& rect [[buffer(0)]])
{
    float2 p = float2((vid << 1) & 2, vid & 2);
    BlitOut o;
    o.position = float4(p * 2.0 - 1.0, 0.0, 1.0);
    float2 uv = float2(p.x, 1.0 - p.y);
    o.uv = rect.xy + uv * rect.zw;
    return o;
}

fragment float4 blit_fragment(BlitOut in [[stage_in]], texture2d<float> src [[texture(0)]],
                              sampler s [[sampler(0)]], constant uint& flip [[buffer(0)]])
{
    float2 uv = in.uv;
    if (flip != 0)
        uv.y = 1.0 - uv.y;
    return src.sample(s, uv);
}
)";
    }

    MTL::PixelFormat native_format(PixelFormat f, bool depth24Stencil8)
    {
        switch (f)
        {
            case PixelFormat::R8:
                return MTL::PixelFormatR8Unorm;
            case PixelFormat::RG8:
                return MTL::PixelFormatRG8Unorm;
            case PixelFormat::RGB8:
            case PixelFormat::RGBA8:
                return MTL::PixelFormatRGBA8Unorm;
            case PixelFormat::RGB8Srgb:
            case PixelFormat::RGBA8Srgb:
                return MTL::PixelFormatRGBA8Unorm_sRGB;
            case PixelFormat::BGRA8:
                return MTL::PixelFormatBGRA8Unorm;
            case PixelFormat::BGRA8Srgb:
                return MTL::PixelFormatBGRA8Unorm_sRGB;
            case PixelFormat::RGBA16F:
                return MTL::PixelFormatRGBA16Float;
            case PixelFormat::RGBA32F:
                return MTL::PixelFormatRGBA32Float;
            case PixelFormat::RG32F:
                return MTL::PixelFormatRG32Float;
            case PixelFormat::R32Uint:
                return MTL::PixelFormatR32Uint;
            case PixelFormat::Depth32F:
                return MTL::PixelFormatDepth32Float;
            case PixelFormat::Depth24Stencil8:
                return depth24Stencil8 ? MTL::PixelFormatDepth24Unorm_Stencil8 : MTL::PixelFormatDepth32Float_Stencil8;
            case PixelFormat::Depth32FStencil8:
                return MTL::PixelFormatDepth32Float_Stencil8;
            case PixelFormat::BC1:
                return MTL::PixelFormatBC1_RGBA;
            case PixelFormat::BC1Srgb:
                return MTL::PixelFormatBC1_RGBA_sRGB;
            case PixelFormat::BC2:
                return MTL::PixelFormatBC2_RGBA;
            case PixelFormat::BC2Srgb:
                return MTL::PixelFormatBC2_RGBA_sRGB;
            case PixelFormat::BC3:
                return MTL::PixelFormatBC3_RGBA;
            case PixelFormat::BC3Srgb:
                return MTL::PixelFormatBC3_RGBA_sRGB;
            case PixelFormat::BC4:
                return MTL::PixelFormatBC4_RUnorm;
            case PixelFormat::BC5:
                return MTL::PixelFormatBC5_RGUnorm;
            case PixelFormat::None:
                break;
        }
        throw std::runtime_error("[metal] unsupported pixel format");
    }

    u32 native_pixel_size(PixelFormat f)
    {
        if (f == PixelFormat::RGB8 || f == PixelFormat::RGB8Srgb)
            return 4;
        return pixel_size(f);
    }

    std::unique_ptr<rhi::Device> create_device(const rhi::DeviceDesc& desc)
    {
        return std::make_unique<MtlDevice>(desc);
    }

    MtlDevice::MtlDevice(const rhi::DeviceDesc& desc)
        : window(desc.window)
        , cmd(*this)
        , inFlight(std::ptrdiff_t(std::clamp<u32>(desc.framesInFlight, 1, 16)))
    {
        framePool = NS::AutoreleasePool::alloc()->init();
        select_device(desc.gpuPreference);
        if (!device)
            throw std::runtime_error("[metal] no Metal device found");

        queue = device->newCommandQueue();
        depth24Stencil8 = device->depth24Stencil8PixelFormatSupported();
        readWriteTier2 = device->readWriteTextureSupport() == MTL::ReadWriteTextureTier2;

        deviceCaps.backendName = "Metal";
        deviceCaps.name = ns_string(device->name());
        deviceCaps.uniformAlignment = 256;
        deviceCaps.storageAlignment = 256;
        const MTL::Size threads = device->maxThreadsPerThreadgroup();
        deviceCaps.maxThreadsPerGroup = u32(threads.width);
        for (u32& g : deviceCaps.maxComputeGroups)
            g = 65535;
        deviceCaps.maxStorageBuffers = 31;
        deviceCaps.maxSamplersPerStage = 16;
        deviceCaps.unifiedMemory = device->hasUnifiedMemory();
        deviceCaps.timestamps = false;
        log_caps();

        rings.resize(std::clamp<u32>(desc.framesInFlight, 1, 16));
        build_blit_library();

        MTL::SamplerDescriptor* sd = MTL::SamplerDescriptor::alloc()->init();
        sd->setMinFilter(MTL::SamplerMinMagFilterLinear);
        sd->setMagFilter(MTL::SamplerMinMagFilterLinear);
        sd->setSAddressMode(MTL::SamplerAddressModeClampToEdge);
        sd->setTAddressMode(MTL::SamplerAddressModeClampToEdge);
        linearSampler = device->newSamplerState(sd);
        sd->setMinFilter(MTL::SamplerMinMagFilterNearest);
        sd->setMagFilter(MTL::SamplerMinMagFilterNearest);
        nearestSampler = device->newSamplerState(sd);
        sd->release();

        create_empty_resources();
        create_timestamp_buffer();

        if (!desc.headless)
            create_swapchain(desc);

        begin_frame();
    }

    MtlDevice::~MtlDevice()
    {
        commit_and_wait();
        for (size_t i = 1; i < rings.size(); ++i)
            inFlight.acquire();
        if (MTL::CommandBuffer* cb = cmd.finish())
            cb->release();
        if (imguiReady)
            imgui_shutdown();
        for (FrameRing& r : rings)
            release_ring(r);
        buffers.each(
            [](MtlBuffer& b)
            {
                if (b.buffer)
                    b.buffer->release();
                if (b.readbackCopy)
                    b.readbackCopy->release();
            });
        textures.each(
            [](MtlTexture& t)
            {
                if (t.texture && !t.swapchain)
                    t.texture->release();
            });
        shaders.each(
            [](MtlShader& s)
            {
                for (MTL::Function* f : {s.vertex, s.fragment, s.kernel})
                    if (f)
                        f->release();
            });
        samplers.each(
            [](MtlSampler& s)
            {
                if (s.state)
                    s.state->release();
            });
        pipelines.each(
            [](MtlPipeline& p)
            {
                if (p.state)
                    p.state->release();
            });
        computePipelines.each(
            [](MtlComputePipeline& p)
            {
                if (p.state)
                    p.state->release();
            });
        for (auto& [d, state] : depthStates)
            state->release();
        if (timestampBuffer)
            timestampBuffer->release();
        for (MTL::Resource* r : std::initializer_list<MTL::Resource*>{emptyBuffer, emptyTexture, emptyCube, emptyArray})
            if (r)
                r->release();
        for (auto& [format, p] : blitPipelines)
            p->release();
        if (linearSampler)
            linearSampler->release();
        if (nearestSampler)
            nearestSampler->release();
        if (blitLibrary)
            blitLibrary->release();
        if (view)
            SDL_Metal_DestroyView(view);
        if (queue)
            queue->release();
        if (device)
            device->release();
        if (framePool)
            framePool->release();
    }

    void MtlDevice::select_device(int preference)
    {
        NS::Array* all = MTL::CopyAllDevices();
        LOG(Info) << string_format("[metal] %lu device(s)", all ? static_cast<unsigned long>(all->count()) : 0ul);
        MTL::Device* discrete = nullptr;
        MTL::Device* integrated = nullptr;
        for (NS::UInteger i = 0; all && i < all->count(); ++i)
        {
            auto* d = all->object<MTL::Device>(i);
            LOG(Info) << string_format("[metal]   %s: %s, %s memory, read-write textures %s, argument buffers %s",
                        ns_string(d->name()).c_str(), d->lowPower() ? "integrated" : "discrete",
                        d->hasUnifiedMemory() ? "unified" : "dedicated", rw_tier_name(d->readWriteTextureSupport()),
                        arg_tier_name(d->argumentBuffersSupport()));
            if (d->isHeadless())
                continue;
            if (d->lowPower() && !integrated)
                integrated = d;
            if (!d->lowPower() && !discrete)
                discrete = d;
        }

        MTL::Device* chosen = nullptr;
        if (preference == 2)
            chosen = discrete ? discrete : integrated;
        else if (preference == 1)
            chosen = integrated ? integrated : discrete;
        if (chosen)
            device = chosen->retain();
        else
            device = MTL::CreateSystemDefaultDevice();
        if (all)
            all->release();
    }

    void MtlDevice::log_caps() const
    {
        const MTL::Size threads = device->maxThreadsPerThreadgroup();
        LOG(Debug) << string_format("[metal] using %s (%s)", deviceCaps.name.c_str(), device->lowPower() ? "integrated" : "discrete");
        LOG(Debug) << string_format("[metal]   unified memory: %s, Mac2 family: %s", device->hasUnifiedMemory() ? "yes" : "no",
                    device->supportsFamily(MTL::GPUFamilyMac2) ? "yes" : "no");
        LOG(Debug) << string_format("[metal]   read-write textures: %s, argument buffers: %s",
                    rw_tier_name(device->readWriteTextureSupport()), arg_tier_name(device->argumentBuffersSupport()));
        LOG(Debug) << string_format("[metal]   max threads per threadgroup: %lux%lux%lu, threadgroup memory: %lu bytes",
                    static_cast<unsigned long>(threads.width), static_cast<unsigned long>(threads.height),
                    static_cast<unsigned long>(threads.depth),
                    static_cast<unsigned long>(device->maxThreadgroupMemoryLength()));
        LOG(Debug) << string_format("[metal]   max buffer: %llu MB, recommended working set: %llu MB",
                    static_cast<unsigned long long>(device->maxBufferLength() >> 20),
                    static_cast<unsigned long long>(device->recommendedMaxWorkingSetSize() >> 20));
        LOG(Debug) << string_format("[metal]   depth24 stencil8: %s, BC textures: %s", depth24Stencil8 ? "yes" : "no",
                    device->supportsBCTextureCompression() ? "yes" : "no");
        LOG(Debug) << string_format("[metal]   timestamp counters at stage/draw/dispatch/blit boundary: %s/%s/%s/%s",
                    device->supportsCounterSampling(MTL::CounterSamplingPointAtStageBoundary) ? "yes" : "no",
                    device->supportsCounterSampling(MTL::CounterSamplingPointAtDrawBoundary) ? "yes" : "no",
                    device->supportsCounterSampling(MTL::CounterSamplingPointAtDispatchBoundary) ? "yes" : "no",
                    device->supportsCounterSampling(MTL::CounterSamplingPointAtBlitBoundary) ? "yes" : "no");
        LOG(Debug) << string_format("[metal]   read_write formats: %s",
                    readWriteTier2 ? "R32Float R32Uint R32Sint RGBA32Float RGBA32Uint RGBA32Sint RGBA16Float "
                                     "RGBA16Uint RGBA16Sint RGBA8Unorm RGBA8Uint RGBA8Sint R16Float R16Uint R16Sint "
                                     "R8Unorm R8Uint R8Sint"
                                   : "R32Float R32Uint R32Sint");
        LOG(Debug) << string_format("[metal]   paint texture: r32ui read_write (works on every tier)");
    }

    void MtlDevice::create_swapchain(const rhi::DeviceDesc& desc)
    {
        if (!window)
            throw std::runtime_error("[metal] the Metal backend needs a window");
        view = SDL_Metal_CreateView(window);
        if (!view)
            throw std::runtime_error(SDL_GetError());
        layer = reinterpret_cast<CA::MetalLayer*>(SDL_Metal_GetLayer(view));
        layer->setDevice(device);
        layer->setPixelFormat(MTL::PixelFormatBGRA8Unorm_sRGB);
        layer->setFramebufferOnly(true);
        if (responds(layer, "setDisplaySyncEnabled:"))
            send_bool(layer, "setDisplaySyncEnabled:", desc.vsync);
        if (responds(layer, "setMaximumDrawableCount:"))
            send_uint(layer, "setMaximumDrawableCount:", 3);

        int w = 0, h = 0;
        SDL_Metal_GetDrawableSize(window, &w, &h);
        swapWidth = u32(std::max(w, 1));
        swapHeight = u32(std::max(h, 1));
        layer->setDrawableSize(CGSize{double(swapWidth), double(swapHeight)});

        MtlTexture sc;
        sc.swapchain = true;
        sc.format = PixelFormat::BGRA8Srgb;
        sc.native = MTL::PixelFormatBGRA8Unorm_sRGB;
        sc.width = swapWidth;
        sc.height = swapHeight;
        swapchain = textures.add(std::move(sc));
    }

    void MtlDevice::build_blit_library()
    {
        NS::Error* error = nullptr;
        NS::String* src = NS::String::string(blit_source, NS::UTF8StringEncoding);
        blitLibrary = device->newLibrary(src, nullptr, &error);
        if (!blitLibrary)
            throw std::runtime_error(
                std::format("[metal] internal blit shader failed: {}",
                            error ? ns_string(error->localizedDescription()) : std::string("unknown error")));
    }

    MTL::RenderPipelineState* MtlDevice::blit_pipeline(MTL::PixelFormat format)
    {
        for (auto& [f, p] : blitPipelines)
            if (f == format)
                return p;

        MTL::Function* vs = blitLibrary->newFunction(NS::String::string("blit_vertex", NS::UTF8StringEncoding));
        MTL::Function* fs = blitLibrary->newFunction(NS::String::string("blit_fragment", NS::UTF8StringEncoding));
        MTL::RenderPipelineDescriptor* d = MTL::RenderPipelineDescriptor::alloc()->init();
        d->setVertexFunction(vs);
        d->setFragmentFunction(fs);
        d->colorAttachments()->object(0)->setPixelFormat(format);
        NS::Error* error = nullptr;
        MTL::RenderPipelineState* p = device->newRenderPipelineState(d, &error);
        d->release();
        vs->release();
        fs->release();
        if (!p)
            throw std::runtime_error(
                std::format("[metal] blit pipeline failed: {}",
                            error ? ns_string(error->localizedDescription()) : std::string("unknown error")));
        blitPipelines.emplace_back(format, p);
        return p;
    }

    MTL::Buffer* MtlDevice::native_buffer(rhi::BufferId id) const
    {
        auto* self = const_cast<MtlDevice*>(this);
        MtlBuffer* b = self->buffers.get(id);
        return b ? b->buffer : nullptr;
    }

    rhi::BufferId MtlDevice::create_buffer(const rhi::BufferDesc& desc, std::span<const byte> initialData)
    {
        if (desc.size == 0)
            throw std::runtime_error("buffer size is 0");
        if (initialData.size() > desc.size)
            throw std::runtime_error("buffer initial data is bigger than the buffer");

        MtlBuffer b;
        b.size = desc.size;
        b.memory = desc.memory;
        b.cpuVisible = desc.memory != rhi::MemoryHint::GpuOnly;
        const MTL::ResourceOptions options =
            b.cpuVisible ? MTL::ResourceStorageModeShared : MTL::ResourceStorageModePrivate;
        b.buffer = device->newBuffer(NS::UInteger(desc.size), options);
        if (!b.buffer)
            throw std::runtime_error("[metal] buffer allocation failed");
        if (desc.label)
            b.buffer->setLabel(NS::String::string(desc.label, NS::UTF8StringEncoding));

        if (b.cpuVisible)
        {
            std::memset(b.buffer->contents(), 0, size_t(desc.size));
            if (!initialData.empty())
                std::memcpy(b.buffer->contents(), initialData.data(), initialData.size());
            return buffers.add(std::move(b));
        }

        const rhi::BufferId id = buffers.add(std::move(b));
        cmd.fill_buffer(id, 0, desc.size, 0);
        if (!initialData.empty())
            update_buffer(id, 0, initialData);
        return id;
    }

    void MtlDevice::destroy(rhi::BufferId id)
    {
        MtlBuffer b;
        if (!buffers.remove(id, b))
            return;
        if (b.buffer)
            b.buffer->release();
        if (b.readbackCopy)
            b.readbackCopy->release();
    }

    MTL::Buffer* MtlDevice::readback_copy(MtlBuffer& b, std::uint64_t bytes)
    {
        if (b.readbackCopy && b.readbackCopy->length() >= bytes)
            return b.readbackCopy;
        if (b.readbackCopy)
            b.readbackCopy->release();
        b.readbackCopy = device->newBuffer(NS::UInteger(bytes), MTL::ResourceStorageModePrivate);
        if (!b.readbackCopy)
            throw std::runtime_error("[metal] buffer allocation failed");
        return b.readbackCopy;
    }

    void MtlDevice::update_buffer(rhi::BufferId id, std::uint64_t offset, std::span<const byte> data)
    {
        if (offset + data.size() > buffers.at(id).size)
            throw std::runtime_error("buffer update out of range");
        if (data.empty())
            return;
        const rhi::TransientAlloc staging = stage(data.size());
        std::memcpy(staging.cpu, data.data(), data.size());
        MTL::Buffer* src = native_buffer(staging.buffer);
        MtlBuffer& b = buffers.at(id);
        cmd.blit_encoder()->copyFromBuffer(src, NS::UInteger(staging.offset), b.buffer, NS::UInteger(offset),
                                           NS::UInteger(data.size()));
        b.lastUse = serial;
    }

    void MtlDevice::read_buffer(rhi::BufferId id, std::uint64_t offset, std::span<byte> out)
    {
        MtlBuffer& b = buffers.at(id);
        if (offset + out.size() > b.size)
            throw std::runtime_error("buffer read out of range");

        if (b.cpuVisible)
        {
            if (b.lastUse >= serial || completed.load() < b.lastUse)
                commit_and_wait();
            std::memcpy(out.data(), static_cast<const byte*>(b.buffer->contents()) + offset, out.size());
            return;
        }

        MTL::Buffer* staging = device->newBuffer(NS::UInteger(out.size()), MTL::ResourceStorageModeShared);
        cmd.blit_encoder()->copyFromBuffer(b.buffer, NS::UInteger(offset), staging, 0, NS::UInteger(out.size()));
        commit_and_wait();
        std::memcpy(out.data(), staging->contents(), out.size());
        staging->release();
    }

    const byte* MtlDevice::mapped(rhi::BufferId id)
    {
        MtlBuffer* b = buffers.get(id);
        return b && b->cpuVisible ? static_cast<const byte*>(b->buffer->contents()) : nullptr;
    }

    rhi::TextureId MtlDevice::create_texture(const rhi::TextureDesc& desc)
    {
        MtlTexture t;
        t.format = desc.format;
        t.native = native_format(desc.format, depth24Stencil8);
        t.type = desc.type;
        t.width = std::max<u32>(desc.width, 1);
        t.height = std::max<u32>(desc.height, 1);
        t.mips = std::max<u32>(desc.mipLevels, 1);

        MTL::TextureDescriptor* d = MTL::TextureDescriptor::alloc()->init();
        d->setTextureType(desc.type == rhi::TextureType::Cube         ? MTL::TextureTypeCube
                          : desc.type == rhi::TextureType::Tex2DArray ? MTL::TextureType2DArray
                                                                       : MTL::TextureType2D);
        if (desc.type == rhi::TextureType::Tex2DArray)
            d->setArrayLength(std::max<u32>(desc.layers, 1));
        d->setPixelFormat(t.native);
        d->setWidth(t.width);
        d->setHeight(t.height);
        d->setMipmapLevelCount(t.mips);
        d->setStorageMode(MTL::StorageModePrivate);
        MTL::TextureUsage usage = MTL::TextureUsageShaderRead;
        if (rhi::has_flag(desc.usage, rhi::TextureUsage::RenderTarget) || is_depth_format(desc.format) ||
            (t.mips > 1 && !is_compressed(desc.format) && desc.swizzle == default_swizzle))
            usage |= MTL::TextureUsageRenderTarget;
        if (rhi::has_flag(desc.usage, rhi::TextureUsage::Storage))
            usage |= MTL::TextureUsageShaderWrite;
        d->setUsage(usage);
        if (desc.swizzle != default_swizzle)
        {
            const auto channel = [&](int shift)
            {
                switch ((desc.swizzle >> shift) & 7)
                {
                    case 0:
                        return MTL::TextureSwizzleRed;
                    case 1:
                        return MTL::TextureSwizzleGreen;
                    case 2:
                        return MTL::TextureSwizzleBlue;
                    case 3:
                        return MTL::TextureSwizzleAlpha;
                    case 4:
                        return MTL::TextureSwizzleZero;
                    default:
                        return MTL::TextureSwizzleOne;
                }
            };
            d->setSwizzle(MTL::TextureSwizzleChannels(channel(24), channel(16), channel(8), channel(0)));
        }
        t.texture = device->newTexture(d);
        d->release();
        if (!t.texture)
            throw std::runtime_error("[metal] texture allocation failed");
        if (desc.label)
            t.texture->setLabel(NS::String::string(desc.label, NS::UTF8StringEncoding));
        return textures.add(std::move(t));
    }

    void MtlDevice::destroy(rhi::TextureId id)
    {
        MtlTexture t;
        if (textures.remove(id, t) && t.texture && !t.swapchain)
            t.texture->release();
    }

    void MtlDevice::upload_texture(rhi::TextureId id, u32 slice, u32 mip, std::span<const byte> pixels)
    {
        MtlTexture& t = textures.at(id);
        const u32 w = std::max<u32>(t.width >> mip, 1), h = std::max<u32>(t.height >> mip, 1);
        if (is_compressed(t.format))
        {
            const std::uint64_t rowBytes = std::uint64_t((w + 3) / 4) * block_size(t.format);
            const std::uint64_t bytes = image_size(t.format, w, h);
            if (pixels.size() < bytes)
                throw std::runtime_error("texture upload is smaller than the texture");
            const rhi::TransientAlloc blocks = stage(bytes);
            std::memcpy(blocks.cpu, pixels.data(), size_t(bytes));
            cmd.blit_encoder()->copyFromBuffer(native_buffer(blocks.buffer), NS::UInteger(blocks.offset),
                                               NS::UInteger(rowBytes), NS::UInteger(bytes), MTL::Size(w, h, 1),
                                               t.texture, slice, mip, MTL::Origin(0, 0, 0));
            return;
        }
        const u32 srcPixel = pixel_size(t.format);
        const u32 dstPixel = native_pixel_size(t.format);
        if (pixels.size() < size_t(w) * h * srcPixel)
            throw std::runtime_error("texture upload is smaller than the texture");

        const std::uint64_t rowBytes = std::uint64_t(w) * dstPixel;
        const rhi::TransientAlloc staging = stage(rowBytes * h);
        byte* dst = static_cast<byte*>(staging.cpu);
        if (srcPixel == dstPixel)
            std::memcpy(dst, pixels.data(), size_t(rowBytes * h));
        else
            for (size_t i = 0, n = size_t(w) * h; i < n; ++i)
            {
                dst[i * 4 + 0] = pixels[i * 3 + 0];
                dst[i * 4 + 1] = pixels[i * 3 + 1];
                dst[i * 4 + 2] = pixels[i * 3 + 2];
                dst[i * 4 + 3] = 255;
            }

        cmd.blit_encoder()->copyFromBuffer(native_buffer(staging.buffer), NS::UInteger(staging.offset),
                                           NS::UInteger(rowBytes), NS::UInteger(rowBytes * h), MTL::Size(w, h, 1),
                                           t.texture, slice, mip, MTL::Origin(0, 0, 0));
    }

    void MtlDevice::read_texture(rhi::TextureId id, u32 slice, u32 mip, std::span<byte> out)
    {
        MtlTexture& t = textures.at(id);
        const u32 w = std::max<u32>(t.width >> mip, 1), h = std::max<u32>(t.height >> mip, 1);
        const u32 nativePixel = native_pixel_size(t.format);
        const u32 outPixel = pixel_size(t.format);
        const std::uint64_t rowBytes = std::uint64_t(w) * nativePixel;
        MTL::Buffer* staging = device->newBuffer(NS::UInteger(rowBytes * h), MTL::ResourceStorageModeShared);
        cmd.blit_encoder()->copyFromTexture(t.texture, slice, mip, MTL::Origin(0, 0, 0), MTL::Size(w, h, 1), staging, 0,
                                            NS::UInteger(rowBytes), NS::UInteger(rowBytes * h));
        commit_and_wait();
        const byte* src = static_cast<const byte*>(staging->contents());
        const size_t texels = std::min(size_t(w) * h, out.size() / std::max<u32>(outPixel, 1));
        if (nativePixel == outPixel)
            std::memcpy(out.data(), src, texels * outPixel);
        else
            for (size_t i = 0; i < texels; ++i)
                std::memcpy(&out[i * outPixel], &src[i * nativePixel], outPixel);
        staging->release();
    }

    rhi::SamplerId MtlDevice::create_sampler(const rhi::SamplerDesc& desc)
    {
        const auto filter = [](rhi::Filter f)
        { return f == rhi::Filter::Linear ? MTL::SamplerMinMagFilterLinear : MTL::SamplerMinMagFilterNearest; };
        const auto wrap = [](rhi::Wrap w)
        {
            return w == rhi::Wrap::Repeat   ? MTL::SamplerAddressModeRepeat
                   : w == rhi::Wrap::Mirror ? MTL::SamplerAddressModeMirrorRepeat
                                            : MTL::SamplerAddressModeClampToEdge;
        };
        MTL::SamplerDescriptor* d = MTL::SamplerDescriptor::alloc()->init();
        d->setMinFilter(filter(desc.min));
        d->setMagFilter(filter(desc.mag));
        d->setMipFilter(desc.mip == rhi::MipFilter::None      ? MTL::SamplerMipFilterNotMipmapped
                        : desc.mip == rhi::MipFilter::Nearest ? MTL::SamplerMipFilterNearest
                                                              : MTL::SamplerMipFilterLinear);
        d->setSAddressMode(wrap(desc.u));
        d->setTAddressMode(wrap(desc.v));
        d->setRAddressMode(wrap(desc.w));
        MtlSampler s;
        s.state = device->newSamplerState(d);
        d->release();
        return samplers.add(std::move(s));
    }

    void MtlDevice::destroy(rhi::SamplerId id)
    {
        MtlSampler s;
        if (samplers.remove(id, s) && s.state)
            s.state->release();
    }

    namespace
    {
        std::string shader_key(const rhi::ShaderDesc& desc)
        {
            std::string key = desc.preciseMath ? "p" : "f";
            for (const rhi::ShaderStageCode& stage : desc.stages)
                key += std::format(":{}:{:x}:{}", int(stage.stage), std::hash<std::string>{}(stage.code), stage.code.size());
            return key;
        }
    }

    MtlShader MtlDevice::compile_functions(const rhi::ShaderDesc& desc) const
    {
        MtlShader shader;
        const auto release = [&]
        {
            for (MTL::Function* f : {shader.vertex, shader.fragment, shader.kernel})
                if (f)
                    f->release();
        };
        for (const rhi::ShaderStageCode& stage : desc.stages)
        {
            NS::Error* error = nullptr;
            MTL::CompileOptions* options = MTL::CompileOptions::alloc()->init();
            if (desc.preciseMath)
                options->setFastMathEnabled(false);
            MTL::Library* library =
                device->newLibrary(NS::String::string(stage.code.c_str(), NS::UTF8StringEncoding), options, &error);
            options->release();
            if (!library)
            {
                release();
                throw std::runtime_error(
                    std::format("[metal] {} {} stage failed to compile:{}", desc.label ? desc.label : "shader",
                                stage.stage == rhi::ShaderStage::Vertex     ? "vertex"
                                : stage.stage == rhi::ShaderStage::Fragment ? "fragment"
                                                                            : "compute",
                                error ? ns_string(error->localizedDescription()) : std::string("unknown error")));
            }
            MTL::Function* fn = library->newFunction(NS::String::string(stage.entry.c_str(), NS::UTF8StringEncoding));
            library->release();
            if (!fn)
            {
                release();
                throw std::runtime_error("[metal] entry point " + stage.entry + " not found");
            }
            if (stage.stage == rhi::ShaderStage::Vertex)
                shader.vertex = fn;
            else if (stage.stage == rhi::ShaderStage::Fragment)
                shader.fragment = fn;
            else
            {
                shader.kernel = fn;
                shader.compute = true;
            }
        }
        return shader;
    }

    u32 MtlDevice::shader_slots() const { return std::clamp(std::thread::hardware_concurrency() / 2, 1u, 8u); }

    void MtlDevice::prime_shader(const rhi::ShaderDesc& desc)
    {
        if (desc.kind != rhi::ShaderCodeKind::Msl)
            return;
        std::string key = shader_key(desc);
        {
            std::lock_guard lock(primedMutex);
            if (primedShaders.contains(key))
                return;
        }
        NS::AutoreleasePool* pool = NS::AutoreleasePool::alloc()->init();
        MtlShader shader;
        try
        {
            shader = compile_functions(desc);
        }
        catch (const std::exception&)
        {
            pool->release();
            return;
        }
        pool->release();
        std::lock_guard lock(primedMutex);
        if (primedShaders.try_emplace(std::move(key), shader).second)
            return;
        for (MTL::Function* f : {shader.vertex, shader.fragment, shader.kernel})
            if (f)
                f->release();
    }

    rhi::ShaderId MtlDevice::create_shader(const rhi::ShaderDesc& desc, rhi::ShaderReflection& reflection)
    {
        if (desc.kind != rhi::ShaderCodeKind::Msl)
        {
            reflection = {};
            if (!warnedShaders)
                LOG(Error) << string_format("[metal] the Metal backend only takes MSL from the shader pipeline");
            warnedShaders = true;
            return {};
        }

        MtlShader shader;
        bool primed = false;
        {
            std::lock_guard lock(primedMutex);
            if (!primedShaders.empty())
                if (const auto it = primedShaders.find(shader_key(desc)); it != primedShaders.end())
                {
                    shader = std::move(it->second);
                    primedShaders.erase(it);
                    primed = true;
                }
        }
        if (!primed)
            shader = compile_functions(desc);
        shader.bindings = reflection.bindings;
        for (int i = 0; i < 3; ++i)
            shader.localSize[i] = std::max<u32>(reflection.localSize[i], 1);
        return shaders.add(std::move(shader));
    }

    void MtlDevice::destroy(rhi::ShaderId id)
    {
        MtlShader s;
        if (!shaders.remove(id, s))
            return;
        for (MTL::Function* f : {s.vertex, s.fragment, s.kernel})
            if (f)
                f->release();
    }

    namespace
    {
        MTL::BlendFactor blend_factor(BlendFactor f)
        {
            switch (f)
            {
                case BlendFactor::Zero:
                    return MTL::BlendFactorZero;
                case BlendFactor::One:
                    return MTL::BlendFactorOne;
                case BlendFactor::DstColor:
                    return MTL::BlendFactorDestinationColor;
                case BlendFactor::InvDstColor:
                    return MTL::BlendFactorOneMinusDestinationColor;
                case BlendFactor::SrcAlpha:
                    return MTL::BlendFactorSourceAlpha;
                case BlendFactor::InvSrcAlpha:
                    return MTL::BlendFactorOneMinusSourceAlpha;
                case BlendFactor::DstAlpha:
                    return MTL::BlendFactorDestinationAlpha;
                case BlendFactor::InvDstAlpha:
                    return MTL::BlendFactorOneMinusDestinationAlpha;
                case BlendFactor::SrcColor:
                    return MTL::BlendFactorSourceColor;
                case BlendFactor::InvSrcColor:
                    return MTL::BlendFactorOneMinusSourceColor;
            }
            return MTL::BlendFactorOne;
        }

        MTL::BlendOperation blend_op(BlendOp o)
        {
            switch (o)
            {
                case BlendOp::Add:
                    return MTL::BlendOperationAdd;
                case BlendOp::Subtract:
                    return MTL::BlendOperationSubtract;
                case BlendOp::ReverseSubtract:
                    return MTL::BlendOperationReverseSubtract;
                case BlendOp::Min:
                    return MTL::BlendOperationMin;
                case BlendOp::Max:
                    return MTL::BlendOperationMax;
            }
            return MTL::BlendOperationAdd;
        }

        MTL::CompareFunction compare_function(rhi::CompareOp c)
        {
            switch (c)
            {
                case rhi::CompareOp::Never:
                    return MTL::CompareFunctionNever;
                case rhi::CompareOp::Less:
                    return MTL::CompareFunctionLess;
                case rhi::CompareOp::LessEqual:
                    return MTL::CompareFunctionLessEqual;
                case rhi::CompareOp::Equal:
                    return MTL::CompareFunctionEqual;
                case rhi::CompareOp::Greater:
                    return MTL::CompareFunctionGreater;
                case rhi::CompareOp::Always:
                    return MTL::CompareFunctionAlways;
            }
            return MTL::CompareFunctionLess;
        }

        MTL::VertexFormat vertex_format(rhi::VertexAttribFormat f)
        {
            switch (f)
            {
                case rhi::VertexAttribFormat::Float2:
                    return MTL::VertexFormatFloat2;
                case rhi::VertexAttribFormat::Float3:
                    return MTL::VertexFormatFloat3;
                case rhi::VertexAttribFormat::Float4:
                    return MTL::VertexFormatFloat4;
                case rhi::VertexAttribFormat::UShort4:
                    return MTL::VertexFormatUShort4;
                case rhi::VertexAttribFormat::UByte4Norm:
                    return MTL::VertexFormatUChar4Normalized;
            }
            return MTL::VertexFormatFloat4;
        }

        bool integer_type(MTL::DataType t)
        {
            switch (t)
            {
                case MTL::DataTypeInt:
                case MTL::DataTypeInt2:
                case MTL::DataTypeInt3:
                case MTL::DataTypeInt4:
                case MTL::DataTypeUInt:
                case MTL::DataTypeUInt2:
                case MTL::DataTypeUInt3:
                case MTL::DataTypeUInt4:
                case MTL::DataTypeShort:
                case MTL::DataTypeShort2:
                case MTL::DataTypeShort3:
                case MTL::DataTypeShort4:
                case MTL::DataTypeUShort:
                case MTL::DataTypeUShort2:
                case MTL::DataTypeUShort3:
                case MTL::DataTypeUShort4:
                    return true;
                default:
                    return false;
            }
        }

        constexpr std::uint64_t empty_buffer_bytes = 64u << 10;
        constexpr NS::UInteger default_integer_offset = 16;
    }

    void MtlDevice::create_empty_resources()
    {
        std::vector<byte> zero(empty_buffer_bytes, 0);
        const float one[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        std::memcpy(zero.data(), one, sizeof(one));
        emptyBuffer = device->newBuffer(zero.data(), NS::UInteger(zero.size()), MTL::ResourceStorageModeShared);
        emptyBuffer->setLabel(NS::String::string("empty buffer", NS::UTF8StringEncoding));

        const u32 pixel = 0;
        MTL::TextureDescriptor* d = MTL::TextureDescriptor::texture2DDescriptor(MTL::PixelFormatRGBA8Unorm, 1, 1, false);
        d->setUsage(MTL::TextureUsageShaderRead);
        d->setStorageMode(MTL::StorageModeManaged);
        emptyTexture = device->newTexture(d);
        emptyTexture->replaceRegion(MTL::Region(0, 0, 1, 1), 0, &pixel, 4);
        MTL::TextureDescriptor* c = MTL::TextureDescriptor::textureCubeDescriptor(MTL::PixelFormatRGBA8Unorm, 1, false);
        c->setUsage(MTL::TextureUsageShaderRead);
        c->setStorageMode(MTL::StorageModeManaged);
        emptyCube = device->newTexture(c);
        for (NS::UInteger f = 0; f < 6; ++f)
            emptyCube->replaceRegion(MTL::Region(0, 0, 1, 1), 0, f, &pixel, 4, 4);
        MTL::TextureDescriptor* a = MTL::TextureDescriptor::texture2DDescriptor(MTL::PixelFormatRGBA8Unorm, 1, 1, false);
        a->setTextureType(MTL::TextureType2DArray);
        a->setArrayLength(1);
        a->setUsage(MTL::TextureUsageShaderRead);
        a->setStorageMode(MTL::StorageModeManaged);
        emptyArray = device->newTexture(a);
        emptyArray->replaceRegion(MTL::Region(0, 0, 1, 1), 0, 0, &pixel, 4, 4);
    }

    namespace
    {
        constexpr u32 timestamp_capacity = 4096;
    }

    void MtlDevice::create_timestamp_buffer()
    {
        if (!device->supportsCounterSampling(MTL::CounterSamplingPointAtDrawBoundary) ||
            !device->supportsCounterSampling(MTL::CounterSamplingPointAtDispatchBoundary) ||
            !device->supportsCounterSampling(MTL::CounterSamplingPointAtBlitBoundary))
            return;
        MTL::CounterSet* timestamps = nullptr;
        const NS::Array* sets = device->counterSets();
        for (NS::UInteger i = 0; sets && i < sets->count(); ++i)
        {
            auto* set = sets->object<MTL::CounterSet>(i);
            if (ns_string(set->name()) == ns_string(MTL::CommonCounterSetTimestamp))
                timestamps = set;
        }
        if (!timestamps)
            return;
        MTL::CounterSampleBufferDescriptor* d = MTL::CounterSampleBufferDescriptor::alloc()->init();
        d->setCounterSet(timestamps);
        d->setStorageMode(MTL::StorageModeShared);
        d->setSampleCount(timestamp_capacity);
        d->setLabel(NS::String::string("timestamps", NS::UTF8StringEncoding));
        NS::Error* error = nullptr;
        timestampBuffer = device->newCounterSampleBuffer(d, &error);
        d->release();
        if (!timestampBuffer)
        {
            std::fprintf(stderr, "[metal] timestamp counters unavailable: %s",
                         error ? ns_string(error->localizedDescription()).c_str() : "unknown error");
            return;
        }
        for (u32 q = timestamp_capacity - 1; q >= 1; --q)
            freeTimestamps.push_back(q);
        device->sampleTimestamps(&calibrationCpu, &calibrationGpu);
        calibrationNs = double(calibrationGpu);
        deviceCaps.timestamps = true;
    }

    void MtlDevice::calibrate_timestamps()
    {
        MTL::Timestamp cpu = 0, gpu = 0;
        device->sampleTimestamps(&cpu, &gpu);
        if (cpu - calibrationCpu < 200'000'000 || gpu <= calibrationGpu)
            return;
        calibrationNs += double(gpu - calibrationGpu) * gpuTickNs;
        gpuTickNs = double(cpu - calibrationCpu) / double(gpu - calibrationGpu);
        calibrationCpu = cpu;
        calibrationGpu = gpu;
    }

    u32 MtlDevice::create_timestamp()
    {
        if (freeTimestamps.empty())
            return 0;
        const u32 q = freeTimestamps.back();
        freeTimestamps.pop_back();
        return q;
    }

    void MtlDevice::destroy_timestamp(u32 query)
    {
        if (timestampBuffer && query > 0 && query < timestamp_capacity)
            freeTimestamps.push_back(query);
    }

    std::uint64_t MtlDevice::memory_used() const { return device->currentAllocatedSize(); }

    bool MtlDevice::timestamp_value(u32 query, std::uint64_t& nanoseconds)
    {
        nanoseconds = 0;
        if (!timestampBuffer || query == 0 || query >= timestamp_capacity)
            return false;
        NS::Data* data = timestampBuffer->resolveCounterRange(NS::Range::Make(query, 1));
        if (!data || data->length() < sizeof(MTL::CounterResultTimestamp))
            return false;
        const auto* r = static_cast<const MTL::CounterResultTimestamp*>(data_bytes(data));
        if (r->timestamp == MTL::CounterErrorValue)
            return false;
        calibrate_timestamps();
        const double sinceCalibration = double(std::int64_t(r->timestamp - calibrationGpu)) * gpuTickNs;
        nanoseconds = std::uint64_t(std::max(1.0, calibrationNs + sinceCalibration));
        return true;
    }

    MTL::DepthStencilState* MtlDevice::depth_state(const rhi::DepthState& d)
    {
        for (const auto& [key, state] : depthStates)
            if (key == d)
                return state;
        MTL::DepthStencilDescriptor* desc = MTL::DepthStencilDescriptor::alloc()->init();
        desc->setDepthCompareFunction(d.test ? compare_function(d.compare) : MTL::CompareFunctionAlways);
        desc->setDepthWriteEnabled(d.write);
        MTL::DepthStencilState* state = device->newDepthStencilState(desc);
        desc->release();
        depthStates.emplace_back(d, state);
        return state;
    }

    MtlPipeline MtlDevice::compile_pipeline(const rhi::GraphicsPipelineDesc& desc) const
    {
        const MtlShader* shader = const_cast<MtlDevice*>(this)->shaders.get(desc.shader);
        if (!shader || shader->compute || !shader->vertex)
            return {};

        MTL::RenderPipelineDescriptor* d = MTL::RenderPipelineDescriptor::alloc()->init();
        if (desc.label)
            d->setLabel(NS::String::string(desc.label, NS::UTF8StringEncoding));
        d->setVertexFunction(shader->vertex);
        d->setFragmentFunction(shader->fragment);

        for (u32 i = 0; i < desc.colorCount; ++i)
        {
            auto* a = d->colorAttachments()->object(i);
            a->setPixelFormat(native_format(desc.colorFormats[i], depth24Stencil8));
            a->setBlendingEnabled(desc.blend.enabled);
            if (desc.blend.enabled)
            {
                const MTL::BlendFactor src = blend_factor(desc.blend.src), dst = blend_factor(desc.blend.dst);
                a->setSourceRGBBlendFactor(src);
                a->setSourceAlphaBlendFactor(src);
                a->setDestinationRGBBlendFactor(dst);
                a->setDestinationAlphaBlendFactor(dst);
                a->setRgbBlendOperation(blend_op(desc.blend.op));
                a->setAlphaBlendOperation(blend_op(desc.blend.op));
            }
        }
        if (desc.depthFormat != PixelFormat::None)
        {
            const MTL::PixelFormat depth = native_format(desc.depthFormat, depth24Stencil8);
            d->setDepthAttachmentPixelFormat(depth);
            if (has_stencil(desc.depthFormat))
                d->setStencilAttachmentPixelFormat(depth);
        }

        MtlPipeline p;
        MTL::VertexDescriptor* v = MTL::VertexDescriptor::alloc()->init();
        const NS::Array* inputs = shader->vertex->vertexAttributes();
        for (NS::UInteger i = 0; inputs && i < inputs->count(); ++i)
        {
            const auto* input = inputs->object<MTL::VertexAttribute>(i);
            if (!input->active())
                continue;
            const NS::UInteger location = input->attributeIndex();
            auto* attr = v->attributes()->object(location);
            const auto it = std::find_if(desc.vertex.attributes.begin(), desc.vertex.attributes.end(),
                                         [&](const rhi::VertexAttribute& a) { return a.location == location; });
            if (it != desc.vertex.attributes.end() && desc.vertex.stride > 0)
            {
                attr->setFormat(vertex_format(it->format));
                attr->setOffset(it->offset);
                attr->setBufferIndex(vertex_buffer_slot);
                p.vertexBuffer = true;
            }
            else
            {
                const bool integer = integer_type(input->attributeType());
                attr->setFormat(integer ? MTL::VertexFormatUInt4 : MTL::VertexFormatFloat4);
                attr->setOffset(integer ? default_integer_offset : 0);
                attr->setBufferIndex(default_attribute_slot);
                p.defaultAttributes = true;
            }
        }
        if (p.vertexBuffer)
        {
            auto* layout = v->layouts()->object(vertex_buffer_slot);
            layout->setStride(desc.vertex.stride);
            layout->setStepFunction(MTL::VertexStepFunctionPerVertex);
        }
        if (p.defaultAttributes)
        {
            auto* layout = v->layouts()->object(default_attribute_slot);
            layout->setStride(32);
            layout->setStepFunction(MTL::VertexStepFunctionConstant);
            layout->setStepRate(0);
        }
        d->setVertexDescriptor(v);
        v->release();

        NS::Error* error = nullptr;
        p.state = device->newRenderPipelineState(d, &error);
        d->release();
        if (!p.state)
        {
            std::fprintf(stderr, "[metal] pipeline %s failed: %s", desc.label ? desc.label : "",
                         error ? ns_string(error->localizedDescription()).c_str() : "unknown error");
            return {};
        }

        return p;
    }

    rhi::PipelineId MtlDevice::add_pipeline(const rhi::GraphicsPipelineDesc& desc, MtlPipeline&& p)
    {
        const MtlShader* shader = shaders.get(desc.shader);
        if (!shader || !p.state)
            return {};
        p.depth = depth_state(desc.depthFormat != PixelFormat::None ? desc.depth : rhi::DepthState{false, false});
        p.cull = desc.raster.cull == rhi::CullMode::Back    ? MTL::CullModeBack
                 : desc.raster.cull == rhi::CullMode::Front ? MTL::CullModeFront
                                                            : MTL::CullModeNone;
        p.fill = desc.raster.wireframe ? MTL::TriangleFillModeLines : MTL::TriangleFillModeFill;
        p.depthBias = desc.raster.depthBias;
        p.biasConstant = desc.raster.depthBiasConstant;
        p.biasSlope = desc.raster.depthBiasSlope;
        p.bindings = shader->bindings;
        return pipelines.add(std::move(p));
    }

    rhi::PipelineId MtlDevice::create_pipeline(const rhi::GraphicsPipelineDesc& desc)
    {
        return add_pipeline(desc, compile_pipeline(desc));
    }

    void MtlDevice::create_pipelines(std::span<const rhi::GraphicsPipelineDesc> descs, std::span<rhi::PipelineId> ids)
    {
        std::vector<MtlPipeline> compiled(descs.size());
        core::parallel_for(descs.size(),
                           [&](size_t i)
                           {
                               NS::AutoreleasePool* pool = NS::AutoreleasePool::alloc()->init();
                               compiled[i] = compile_pipeline(descs[i]);
                               pool->release();
                           });
        for (size_t i = 0; i < descs.size(); ++i)
            ids[i] = add_pipeline(descs[i], std::move(compiled[i]));
    }

    void MtlDevice::destroy(rhi::PipelineId id)
    {
        MtlPipeline p;
        if (pipelines.remove(id, p) && p.state)
            p.state->release();
    }

    rhi::ComputePipelineId MtlDevice::create_pipeline(const rhi::ComputePipelineDesc& desc)
    {
        const MtlShader* shader = shaders.get(desc.shader);
        if (!shader || !shader->kernel)
            return {};
        NS::Error* error = nullptr;
        MtlComputePipeline p;
        p.state = device->newComputePipelineState(shader->kernel, &error);
        if (!p.state)
            throw std::runtime_error(std::format("[metal] compute pipeline {} failed: {}", desc.label ? desc.label : "",
                                                 error ? ns_string(error->localizedDescription()) : "unknown error"));
        const u32 threads = shader->localSize[0] * shader->localSize[1] * shader->localSize[2];
        if (threads > p.state->maxTotalThreadsPerThreadgroup())
        {
            const NS::UInteger limit = p.state->maxTotalThreadsPerThreadgroup();
            p.state->release();
            throw std::runtime_error(std::format("[metal] compute pipeline {} needs {} threads per group, the GPU allows {}",
                                                 desc.label ? desc.label : "", threads, limit));
        }
        p.bindings = shader->bindings;
        std::copy(std::begin(shader->localSize), std::end(shader->localSize), std::begin(p.localSize));
        return computePipelines.add(std::move(p));
    }

    void MtlDevice::destroy(rhi::ComputePipelineId id)
    {
        MtlComputePipeline p;
        if (computePipelines.remove(id, p) && p.state)
            p.state->release();
    }

    void MtlDevice::add_chunk(FrameRing& ring, std::uint64_t minBytes)
    {
        std::uint64_t cap = ring.chunks.empty() ? initial_ring_bytes : ring.chunks.back().capacity * 2;
        while (cap < minBytes)
            cap *= 2;
        TransientChunk c;
        c.capacity = cap;
        const MTL::ResourceOptions options =
            deviceCaps.unifiedMemory ? MTL::ResourceStorageModeShared : MTL::ResourceStorageModeManaged;
        c.native = device->newBuffer(NS::UInteger(cap), options);
        c.native->setLabel(NS::String::string("transient ring", NS::UTF8StringEncoding));
        MtlBuffer b;
        b.buffer = c.native->retain();
        b.size = cap;
        b.memory = rhi::MemoryHint::Upload;
        b.cpuVisible = true;
        c.buffer = buffers.add(std::move(b));
        ring.chunks.push_back(c);
    }

    void MtlDevice::release_ring(FrameRing& ring)
    {
        for (TransientChunk& c : ring.chunks)
        {
            destroy(c.buffer);
            c.native->release();
        }
        ring.chunks.clear();
    }

    rhi::TransientAlloc MtlDevice::allocate_transient(std::uint64_t bytes, rhi::BufferUsage usage)
    {
        const std::uint64_t align = rhi::has_flag(usage, rhi::BufferUsage::Vertex) ? 16 : deviceCaps.uniformAlignment;
        FrameRing& ring = rings[ringIndex];
        if (ring.chunks.empty())
            add_chunk(ring, bytes);
        TransientChunk* c = &ring.chunks.back();
        std::uint64_t offset = align_up(c->used, align);
        if (offset + bytes > c->capacity)
        {
            add_chunk(ring, bytes);
            c = &ring.chunks.back();
            offset = 0;
        }
        c->used = offset + std::max<std::uint64_t>(bytes, 1);
        return {c->buffer, offset, static_cast<byte*>(c->native->contents()) + offset};
    }

    rhi::TransientAlloc MtlDevice::stage(std::uint64_t bytes)
    {
        return allocate_transient(bytes, rhi::BufferUsage::TransferSrc);
    }

    void MtlDevice::flush_ring()
    {
        if (deviceCaps.unifiedMemory)
            return;
        for (TransientChunk& c : rings[ringIndex].chunks)
            if (c.used > 0)
                c.native->didModifyRange(NS::Range::Make(0, NS::UInteger(c.used)));
    }

    void MtlDevice::begin_frame()
    {
        inFlight.acquire();
        FrameRing& ring = rings[ringIndex];
        if (ring.chunks.size() > 1)
        {
            std::uint64_t total = 0;
            for (const TransientChunk& c : ring.chunks)
                total += c.capacity;
            release_ring(ring);
            add_chunk(ring, total);
        }
        for (TransientChunk& c : ring.chunks)
            c.used = 0;
        cmd.start(queue->commandBuffer()->retain());
    }

    void MtlDevice::commit_and_wait()
    {
        flush_ring();
        MTL::CommandBuffer* cb = cmd.finish();
        if (cb)
        {
            cb->commit();
            cb->waitUntilCompleted();
            cb->release();
        }
        cmd.start(queue->commandBuffer()->retain());
        if (serial > 1)
            completed.store(std::max(completed.load(), serial - 1));
    }

    rhi::TextureId MtlDevice::swapchain_texture()
    {
        if (!layer)
            return {};
        if (!drawable)
        {
            drawable = layer->nextDrawable();
            if (!drawable)
                return {};
            drawable->retain();
        }
        MtlTexture& sc = textures.at(swapchain);
        sc.texture = drawable->texture();
        sc.width = u32(sc.texture->width());
        sc.height = u32(sc.texture->height());
        return swapchain;
    }

    void MtlDevice::resize(u32 width, u32 height)
    {
        if (!layer || (width == swapWidth && height == swapHeight))
            return;
        swapWidth = std::max<u32>(width, 1);
        swapHeight = std::max<u32>(height, 1);
        layer->setDrawableSize(CGSize{double(swapWidth), double(swapHeight)});
    }

    void MtlDevice::submit()
    {
        flush_ring();
        MTL::CommandBuffer* cb = cmd.finish();
        if (cb)
        {
            cb->commit();
            cb->release();
        }
        cmd.start(queue->commandBuffer()->retain());
    }

    void MtlDevice::present()
    {
        flush_ring();
        MTL::CommandBuffer* cb = cmd.finish();
        const std::uint64_t frame = serial;
        if (cb)
        {
            if (drawable)
                cb->presentDrawable(drawable);
            cb->addCompletedHandler(
                [this, frame](MTL::CommandBuffer*)
                {
                    std::uint64_t prev = completed.load();
                    while (prev < frame && !completed.compare_exchange_weak(prev, frame))
                    {
                    }
                    inFlight.release();
                });
            cb->commit();
            cb->release();
        }
        else
            inFlight.release();

        if (drawable)
        {
            drawable->release();
            drawable = nullptr;
        }
        if (swapchain)
            textures.at(swapchain).texture = nullptr;

        ++serial;
        ringIndex = (ringIndex + 1) % u32(rings.size());
        framePool->release();
        framePool = NS::AutoreleasePool::alloc()->init();
        begin_frame();
    }

    void MtlDevice::wait_idle() { commit_and_wait(); }

    void MtlDevice::imgui_new_frame()
    {
        if (!imguiReady && ImGui::GetCurrentContext())
        {
            imgui_init(device);
            imguiReady = true;
        }
    }

    static void flip_draw_data(ImDrawData& data)
    {
        const float sum = data.DisplayPos.y * 2.0f + data.DisplaySize.y;
        for (int n = 0; n < data.CmdListsCount; ++n)
        {
            for (ImDrawVert& v : data.CmdLists[n]->VtxBuffer)
                v.pos.y = sum - v.pos.y;
            for (ImDrawCmd& c : data.CmdLists[n]->CmdBuffer)
            {
                const float top = c.ClipRect.y;
                c.ClipRect.y = sum - c.ClipRect.w;
                c.ClipRect.w = sum - top;
            }
        }
    }

    void MtlDevice::imgui_render(rhi::TextureId target)
    {
        if (!target || !imguiReady)
        {
            ImGui::Render();
            return;
        }
        cmd.end_encoders();
        MtlTexture& t = textures.at(target);
        MTL::RenderPassDescriptor* pass = MTL::RenderPassDescriptor::renderPassDescriptor();
        auto* color = pass->colorAttachments()->object(0);
        color->setTexture(t.texture);
        color->setLoadAction(MTL::LoadActionLoad);
        color->setStoreAction(MTL::StoreActionStore);
        imgui_frame(pass);
        ImGui::Render();
        if (!t.swapchain)
            flip_draw_data(*ImGui::GetDrawData());
        if (is_srgb(t.format))
            debug::linearize_ui(*ImGui::GetDrawData());
        MTL::RenderCommandEncoder* encoder = cmd.native()->renderCommandEncoder(pass);
        encoder->pushDebugGroup(NS::String::string("imgui", NS::UTF8StringEncoding));
        imgui_draw(ImGui::GetDrawData(), cmd.native(), encoder);
        encoder->popDebugGroup();
        encoder->endEncoding();
    }

    std::uint64_t MtlDevice::imgui_texture(rhi::TextureId id)
    {
        MtlTexture* t = textures.get(id);
        return t && t->type == rhi::TextureType::Tex2D && t->texture ? reinterpret_cast<std::uint64_t>(t->texture) : 0;
    }
}
