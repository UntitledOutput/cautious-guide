#pragma once

#include "graphics/rhi/rhi_device.hpp"
#include "graphics/rhi/rhi_pool.hpp"

#include <unordered_map>
#include <mutex>
#include <array>
#include <atomic>
#include <cstdint>
#include <Foundation/Foundation.hpp>
#include <memory>
#include <Metal/Metal.hpp>
#include <QuartzCore/QuartzCore.hpp>
#include <semaphore>
#include <string>
#include <utility>
#include <vector>

struct SDL_Window;

namespace graphics::mtl
{
    struct MtlBuffer
    {
        MTL::Buffer* buffer = nullptr;
        MTL::Buffer* readbackCopy = nullptr;
        std::uint64_t size = 0;
        rhi::MemoryHint memory = rhi::MemoryHint::GpuOnly;
        std::uint64_t lastUse = 0;
        bool cpuVisible = false;
    };

    struct MtlTexture
    {
        MTL::Texture* texture = nullptr;
        PixelFormat format = PixelFormat::None;
        MTL::PixelFormat native = MTL::PixelFormatInvalid;
        rhi::TextureType type = rhi::TextureType::Tex2D;
        u32 width = 0, height = 0, mips = 1;
        bool swapchain = false;
    };

    struct MtlSampler
    {
        MTL::SamplerState* state = nullptr;
    };

    struct MtlShader
    {
        bool compute = false;
        MTL::Function* vertex = nullptr;
        MTL::Function* fragment = nullptr;
        MTL::Function* kernel = nullptr;
        std::vector<rhi::ShaderBinding> bindings;
        u32 localSize[3] = {1, 1, 1};
    };

    struct MtlPipeline
    {
        MTL::RenderPipelineState* state = nullptr;
        MTL::DepthStencilState* depth = nullptr;
        MTL::CullMode cull = MTL::CullModeNone;
        MTL::TriangleFillMode fill = MTL::TriangleFillModeFill;
        bool depthBias = false;
        float biasConstant = 0.0f, biasSlope = 0.0f;
        bool vertexBuffer = false;
        bool defaultAttributes = false;
        std::vector<rhi::ShaderBinding> bindings;
    };

    struct MtlComputePipeline
    {
        MTL::ComputePipelineState* state = nullptr;
        std::vector<rhi::ShaderBinding> bindings;
        u32 localSize[3] = {1, 1, 1};
    };

    constexpr u32 max_buffer_slots = 31;
    constexpr u32 max_texture_slots = 128;
    constexpr u32 max_sampler_slots = 16;
    constexpr u32 default_attribute_slot = 29;
    constexpr u32 vertex_buffer_slot = 30;

    MTL::PixelFormat native_format(PixelFormat f, bool depth24Stencil8);
    u32 native_pixel_size(PixelFormat f);

    class MtlDevice;

    class MtlCommandBuffer final : public rhi::CommandBuffer
    {
    public:
        explicit MtlCommandBuffer(MtlDevice& device) : dev(device) {}

        void begin_render_pass(const rhi::RenderPassDesc& desc) override;
        void end_render_pass() override;
        void begin_compute_pass(const char* label) override;
        void end_compute_pass() override;

        void set_pipeline(rhi::PipelineId pipeline) override;
        void set_compute_pipeline(rhi::ComputePipelineId pipeline) override;

        void bind_uniform_buffer(u32 slot, rhi::BufferId buffer, std::uint64_t offset, std::uint64_t size) override;
        void bind_storage_buffer(u32 slot, rhi::BufferId buffer, std::uint64_t offset, std::uint64_t size) override;
        void bind_texture(u32 slot, rhi::TextureId texture, rhi::SamplerId sampler, u32 samplerSlot) override;
        void bind_sampler(u32 slot, rhi::SamplerId sampler) override;
        void bind_storage_image(u32 slot, rhi::TextureId texture, Access access) override;

        void set_vertex_buffer(rhi::BufferId buffer, std::uint64_t offset) override;
        void set_index_buffer(rhi::BufferId buffer, rhi::IndexType type) override;
        void set_viewport(int x, int y, int width, int height) override;
        void set_scissor(bool enabled, int x, int y, int width, int height) override;

        void draw(u32 vertexCount, u32 instanceCount, u32 firstVertex) override;
        void draw_indexed(u32 indexCount, u32 instanceCount, u32 firstIndex, int baseVertex) override;
        void dispatch(u32 x, u32 y, u32 z) override;

        void barrier(rhi::Barrier scopes) override;

        void copy_buffer(rhi::BufferId src, std::uint64_t srcOffset, rhi::BufferId dst, std::uint64_t dstOffset,
                         std::uint64_t size) override;
        void fill_buffer(rhi::BufferId buffer, std::uint64_t offset, std::uint64_t size, u8 value) override;
        void copy_texture(const rhi::TextureRegion& src, const rhi::TextureRegion& dst) override;
        void blit_texture(const rhi::TextureRegion& src, const rhi::TextureRegion& dst, rhi::Filter filter) override;
        void copy_texture_to_buffer(const rhi::TextureRegion& src, rhi::BufferId dst, std::uint64_t dstOffset) override;
        void generate_mipmaps(rhi::TextureId texture) override;

        void write_timestamp(u32 query) override;
        void push_debug_group(const char* label) override;
        void pop_debug_group() override;

        MTL::CommandBuffer* native() const { return commandBuffer; }

        MTL::BlitCommandEncoder* blit_encoder();

        MTL::RenderCommandEncoder* render_encoder() const { return render; }

        void start(MTL::CommandBuffer* cb);
        void end_encoders();
        MTL::CommandBuffer* finish();

        u32 pass_width() const { return passWidth; }

        void draw_blit(MTL::Texture* source, const float* rect, const MtlTexture& d, u32 mip, u32 slice, u32 x, u32 y,
                       u32 width, u32 height, bool whole, rhi::Filter filter);

        u32 pass_height() const { return passHeight; }

    private:
        struct BufferSlot
        {
            MTL::Buffer* buffer = nullptr;
            std::uint64_t offset = 0;
        };

        void reset_bindings();
        void apply_render_bindings();
        void apply_compute_bindings();
        MTL::Buffer* slot_buffer(u32 slot, std::uint64_t& offset) const;
        MTL::Texture* slot_texture(const rhi::ShaderBinding& b) const;
        MTL::SamplerState* slot_sampler(u32 slot) const;

        MtlDevice& dev;
        const MtlPipeline* pipeline = nullptr;
        const MtlComputePipeline* computePipeline = nullptr;
        std::array<BufferSlot, max_buffer_slots> bufferSlots{};
        std::array<MTL::Texture*, max_texture_slots> textureSlots{};
        std::array<MTL::SamplerState*, max_sampler_slots> samplerSlots{};
        MTL::Buffer* vertexBuffer = nullptr;
        std::uint64_t vertexOffset = 0;
        MTL::Buffer* indexBuffer = nullptr;
        MTL::IndexType indexType = MTL::IndexTypeUInt32;
        u32 indexSize = 4;
        bool renderStateDirty = true;
        bool computeStateDirty = true;
        MTL::CommandBuffer* commandBuffer = nullptr;
        MTL::RenderCommandEncoder* render = nullptr;
        MTL::ComputeCommandEncoder* compute = nullptr;
        MTL::BlitCommandEncoder* blit = nullptr;
        bool inComputePass = false;
        u32 passWidth = 0, passHeight = 0;
    };

    class MtlDevice final : public rhi::Device
    {
    public:
        explicit MtlDevice(const rhi::DeviceDesc& desc);
        ~MtlDevice() override;

        rhi::Backend backend() const override { return rhi::Backend::Metal; }

        const rhi::DeviceCaps& caps() const override { return deviceCaps; }

        rhi::BufferId create_buffer(const rhi::BufferDesc& desc, std::span<const byte> initialData) override;
        void destroy(rhi::BufferId buffer) override;
        void update_buffer(rhi::BufferId buffer, std::uint64_t offset, std::span<const byte> data) override;
        void read_buffer(rhi::BufferId buffer, std::uint64_t offset, std::span<byte> out) override;
        const byte* mapped(rhi::BufferId buffer) override;

        rhi::TextureId create_texture(const rhi::TextureDesc& desc) override;
        void destroy(rhi::TextureId texture) override;
        void upload_texture(rhi::TextureId texture, u32 slice, u32 mip, std::span<const byte> pixels) override;
        void read_texture(rhi::TextureId texture, u32 slice, u32 mip, std::span<byte> out) override;

        rhi::SamplerId create_sampler(const rhi::SamplerDesc& desc) override;
        void destroy(rhi::SamplerId sampler) override;

        u32 shader_slots() const override;
        bool primes_shaders() const override { return true; }
        void prime_shader(const rhi::ShaderDesc& desc) override;
        rhi::ShaderId create_shader(const rhi::ShaderDesc& desc, rhi::ShaderReflection& reflection) override;
        void destroy(rhi::ShaderId shader) override;
        rhi::PipelineId create_pipeline(const rhi::GraphicsPipelineDesc& desc) override;
        void create_pipelines(std::span<const rhi::GraphicsPipelineDesc> descs, std::span<rhi::PipelineId> ids) override;
        void destroy(rhi::PipelineId pipeline) override;
        rhi::ComputePipelineId create_pipeline(const rhi::ComputePipelineDesc& desc) override;
        void destroy(rhi::ComputePipelineId pipeline) override;

        rhi::TransientAlloc allocate_transient(std::uint64_t bytes, rhi::BufferUsage usage) override;

        u32 create_timestamp() override;
        void destroy_timestamp(u32 query) override;
        bool timestamp_value(u32 query, std::uint64_t& nanoseconds) override;
        std::uint64_t memory_used() const override;

        MTL::CounterSampleBuffer* timestamp_buffer() const { return timestampBuffer; }

        rhi::CommandBuffer& commands() override { return cmd; }

        rhi::TextureId swapchain_texture() override;
        void resize(u32 width, u32 height) override;
        void submit() override;
        void present() override;
        void wait_idle() override;

        std::uint64_t frame_serial() const override { return serial; }

        std::uint64_t completed_serial() override { return completed.load(); }

        void imgui_new_frame() override;
        void imgui_render(rhi::TextureId target) override;
        std::uint64_t imgui_texture(rhi::TextureId texture) override;

        MTL::Device* native() const { return device; }

        MtlBuffer& buffer(rhi::BufferId id) { return buffers.at(id); }

        MtlTexture& texture(rhi::TextureId id) { return textures.at(id); }

        MtlSampler* sampler(rhi::SamplerId id) { return samplers.get(id); }

        MtlPipeline* pipeline(rhi::PipelineId id) { return pipelines.get(id); }

        MtlComputePipeline* compute_pipeline(rhi::ComputePipelineId id) { return computePipelines.get(id); }

        MTL::Buffer* empty_buffer() const { return emptyBuffer; }

        MTL::Texture* empty_texture(rhi::TextureType type) const
        {
            return type == rhi::TextureType::Cube         ? emptyCube
                   : type == rhi::TextureType::Tex2DArray ? emptyArray
                                                          : emptyTexture;
        }

        MTL::SamplerState* empty_sampler() const { return linearSampler; }

        MTL::RenderPipelineState* blit_pipeline(MTL::PixelFormat format);

        MTL::SamplerState* blit_sampler(rhi::Filter filter) const
        {
            return filter == rhi::Filter::Linear ? linearSampler : nearestSampler;
        }

        rhi::TransientAlloc stage(std::uint64_t bytes);
        MTL::Buffer* native_buffer(rhi::BufferId id) const;
        MTL::Buffer* readback_copy(MtlBuffer& b, std::uint64_t bytes);

    private:
        struct TransientChunk
        {
            rhi::BufferId buffer;
            MTL::Buffer* native = nullptr;
            std::uint64_t capacity = 0;
            std::uint64_t used = 0;
        };

        struct FrameRing
        {
            std::vector<TransientChunk> chunks;
        };

        void select_device(int preference);
        void log_caps() const;
        void create_swapchain(const rhi::DeviceDesc& desc);
        void build_blit_library();
        void add_chunk(FrameRing& ring, std::uint64_t minBytes);
        void release_ring(FrameRing& ring);
        void flush_ring();
        void begin_frame();
        void commit_and_wait();
        void create_empty_resources();
        void create_timestamp_buffer();
        void calibrate_timestamps();
        MTL::DepthStencilState* depth_state(const rhi::DepthState& d);

        MTL::Device* device = nullptr;
        MTL::CommandQueue* queue = nullptr;
        SDL_Window* window = nullptr;
        void* view = nullptr;
        CA::MetalLayer* layer = nullptr;
        CA::MetalDrawable* drawable = nullptr;
        NS::AutoreleasePool* framePool = nullptr;
        MTL::Library* blitLibrary = nullptr;
        std::vector<std::pair<MTL::PixelFormat, MTL::RenderPipelineState*>> blitPipelines;
        MTL::SamplerState* linearSampler = nullptr;
        MTL::SamplerState* nearestSampler = nullptr;
        MTL::Buffer* emptyBuffer = nullptr;
        MTL::Texture* emptyTexture = nullptr;
        MTL::Texture* emptyCube = nullptr;
        MTL::Texture* emptyArray = nullptr;
        std::vector<std::pair<rhi::DepthState, MTL::DepthStencilState*>> depthStates;
        MTL::CounterSampleBuffer* timestampBuffer = nullptr;
        std::vector<u32> freeTimestamps;
        MTL::Timestamp calibrationCpu = 0, calibrationGpu = 0;
        double gpuTickNs = 1.0;
        double calibrationNs = 0.0;

        rhi::DeviceCaps deviceCaps;
        MtlCommandBuffer cmd;

        rhi::Pool<MtlBuffer, rhi::BufferId> buffers;
        rhi::Pool<MtlTexture, rhi::TextureId> textures;
        rhi::Pool<MtlSampler, rhi::SamplerId> samplers;
        rhi::Pool<MtlShader, rhi::ShaderId> shaders;
        MtlPipeline compile_pipeline(const rhi::GraphicsPipelineDesc& desc) const;
        rhi::PipelineId add_pipeline(const rhi::GraphicsPipelineDesc& desc, MtlPipeline&& p);
        MtlShader compile_functions(const rhi::ShaderDesc& desc) const;
        std::mutex primedMutex;
        std::unordered_map<std::string, MtlShader> primedShaders;
        rhi::Pool<MtlPipeline, rhi::PipelineId> pipelines;
        rhi::Pool<MtlComputePipeline, rhi::ComputePipelineId> computePipelines;

        std::vector<FrameRing> rings;
        u32 ringIndex = 0;
        std::counting_semaphore<16> inFlight;
        std::uint64_t serial = 1;
        std::atomic<std::uint64_t> completed{0};
        rhi::TextureId swapchain;
        u32 swapWidth = 1, swapHeight = 1;
        bool depth24Stencil8 = false;
        bool readWriteTier2 = false;
        bool imguiReady = false;
        bool warnedShaders = false;
    };
}
