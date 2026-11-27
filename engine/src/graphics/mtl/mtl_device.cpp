#include "graphics/mtl/mtl_device.hpp"

#include "graphics/mtl/mtl_imgui.hpp"

#include <imgui.h>
#include <SDL.h>
#include <SDL_metal.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <format>
#include <memory>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdexcept>
#include <string>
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
            case PixelFormat::R32Uint:
                return MTL::PixelFormatR32Uint;
            case PixelFormat::Depth32F:
                return MTL::PixelFormatDepth32Float;
            case PixelFormat::Depth24Stencil8:
                return depth24Stencil8 ? MTL::PixelFormatDepth24Unorm_Stencil8 : MTL::PixelFormatDepth32Float_Stencil8;
            case PixelFormat::Depth32FStencil8:
                return MTL::PixelFormatDepth32Float_Stencil8;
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
            });
        textures.each(
            [](MtlTexture& t)
            {
                if (t.texture && !t.swapchain)
                    t.texture->release();
            });
        samplers.each(
            [](MtlSampler& s)
            {
                if (s.state)
                    s.state->release();
            });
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
        std::printf("[metal] %lu device(s)\n", all ? static_cast<unsigned long>(all->count()) : 0ul);
        MTL::Device* discrete = nullptr;
        MTL::Device* integrated = nullptr;
        for (NS::UInteger i = 0; all && i < all->count(); ++i)
        {
            auto* d = all->object<MTL::Device>(i);
            std::printf("[metal]   %s: %s, %s memory, read-write textures %s, argument buffers %s\n",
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
        std::printf("[metal] using %s (%s)\n", deviceCaps.name.c_str(), device->lowPower() ? "integrated" : "discrete");
        std::printf("[metal]   unified memory: %s, Mac2 family: %s\n", device->hasUnifiedMemory() ? "yes" : "no",
                    device->supportsFamily(MTL::GPUFamilyMac2) ? "yes" : "no");
        std::printf("[metal]   read-write textures: %s, argument buffers: %s\n",
                    rw_tier_name(device->readWriteTextureSupport()), arg_tier_name(device->argumentBuffersSupport()));
        std::printf("[metal]   max threads per threadgroup: %lux%lux%lu, threadgroup memory: %lu bytes\n",
                    static_cast<unsigned long>(threads.width), static_cast<unsigned long>(threads.height),
                    static_cast<unsigned long>(threads.depth),
                    static_cast<unsigned long>(device->maxThreadgroupMemoryLength()));
        std::printf("[metal]   max buffer: %llu MB, recommended working set: %llu MB\n",
                    static_cast<unsigned long long>(device->maxBufferLength() >> 20),
                    static_cast<unsigned long long>(device->recommendedMaxWorkingSetSize() >> 20));
        std::printf("[metal]   depth24 stencil8: %s, BC textures: %s, counters at stage boundary: %s\n",
                    depth24Stencil8 ? "yes" : "no", device->supportsBCTextureCompression() ? "yes" : "no",
                    device->supportsCounterSampling(MTL::CounterSamplingPointAtStageBoundary) ? "yes" : "no");
        std::printf("[metal]   read_write formats: %s\n",
                    readWriteTier2 ? "R32Float R32Uint R32Sint RGBA32Float RGBA32Uint RGBA32Sint RGBA16Float "
                                     "RGBA16Uint RGBA16Sint RGBA8Unorm RGBA8Uint RGBA8Sint R16Float R16Uint R16Sint "
                                     "R8Unorm R8Uint R8Sint"
                                   : "R32Float R32Uint R32Sint");
        std::printf("[metal]   ink paint texture: r32ui read_write (works on every tier)\n");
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
        if (buffers.remove(id, b) && b.buffer)
            b.buffer->release();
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
        d->setTextureType(desc.type == rhi::TextureType::Cube ? MTL::TextureTypeCube : MTL::TextureType2D);
        d->setPixelFormat(t.native);
        d->setWidth(t.width);
        d->setHeight(t.height);
        d->setMipmapLevelCount(t.mips);
        d->setStorageMode(MTL::StorageModePrivate);
        MTL::TextureUsage usage = MTL::TextureUsageShaderRead;
        if (rhi::has_flag(desc.usage, rhi::TextureUsage::RenderTarget) || is_depth_format(desc.format) || t.mips > 1)
            usage |= MTL::TextureUsageRenderTarget;
        if (rhi::has_flag(desc.usage, rhi::TextureUsage::Storage))
            usage |= MTL::TextureUsageShaderWrite;
        d->setUsage(usage);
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

    rhi::ShaderId MtlDevice::create_shader(const rhi::ShaderDesc& desc, rhi::ShaderReflection& reflection)
    {
        reflection = {};
        if (desc.kind != rhi::ShaderCodeKind::Msl && !warnedShaders)
        {
            std::fprintf(stderr, "[metal] shaders need the SPIR-V pipeline (phase 2); scene drawing is skipped\n");
            warnedShaders = true;
        }
        return {};
    }

    void MtlDevice::destroy(rhi::ShaderId) {}

    rhi::PipelineId MtlDevice::create_pipeline(const rhi::GraphicsPipelineDesc&) { return {}; }

    void MtlDevice::destroy(rhi::PipelineId id)
    {
        MtlPipeline p;
        if (pipelines.remove(id, p) && p.state)
            p.state->release();
    }

    rhi::ComputePipelineId MtlDevice::create_pipeline(const rhi::ComputePipelineDesc&) { return {}; }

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
