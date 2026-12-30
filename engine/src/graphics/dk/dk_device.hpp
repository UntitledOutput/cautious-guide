#pragma once

#include "graphics/dk/dk_memory.hpp"
#include "graphics/rhi/rhi_device.hpp"
#include "graphics/rhi/rhi_pool.hpp"

#include <array>
#include <cstdint>
#include <deko3d.h>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

struct ImDrawData;
struct ImTextureData;

namespace graphics::dk
{
    constexpr u32 no_descriptor = UINT32_MAX;
    constexpr u32 max_attributes = 16;

    struct GpuBuffer
    {
        Allocation memory;
        u64 size = 0;
        rhi::MemoryHint hint = rhi::MemoryHint::GpuOnly;
        u64 lastUse = 0; // frame serial and 0 means the GPU never saw it
        bool transient = false;
    };

    struct GpuTexture
    {
        DkImage image{};
        Allocation memory;
        PixelFormat format = PixelFormat::None;
        DkImageFormat native = DkImageFormat_None;
        rhi::TextureType type = rhi::TextureType::Tex2D;
        u32 width = 0, height = 0, mips = 1, layers = 1;
        u32 descriptor = no_descriptor;
        u32 storageDescriptor = no_descriptor;
        bool swapchain = false;
    };

    struct GpuSampler
    {
        u32 descriptor = no_descriptor;
    };

    // pipelines keep these alive after the shader itself is destroyed
    struct ShaderCode
    {
        std::array<DkShader, 2> stages{}; // vertex and fragment or only compute
        std::array<Allocation, 2> memory{};
        u32 count = 0;
        bool compute = false;
        std::vector<rhi::ShaderBinding> bindings;
    };

    struct GpuShader
    {
        std::shared_ptr<ShaderCode> code;
    };

    struct GpuPipeline
    {
        std::shared_ptr<ShaderCode> code;
        DkRasterizerState raster{};
        DkColorState color{};
        std::array<DkBlendState, rhi::max_color_attachments> blend{};
        DkDepthStencilState depth{};
        std::array<DkVtxAttribState, max_attributes> attributes{};
        u32 attributeCount = 0;
        u32 stride = 0;
        float biasConstant = 0.0f, biasSlope = 0.0f;
    };

    struct GpuComputePipeline
    {
        std::shared_ptr<ShaderCode> code;
    };

    DkImageView slice_view(const GpuTexture& t, u32 mip, u32 slice);
    DkImageFormat native_format(PixelFormat format);
    u32 native_pixel_size(PixelFormat format);

    class Deko3dDevice;

    class Deko3dCommandBuffer final : public rhi::CommandBuffer
    {
    public:
        explicit Deko3dCommandBuffer(Deko3dDevice& dev) : dev(dev) {}

        void start(DkCmdBuf list);
        void reset_slots();
        void forget_bound_state();

        bool in_render_pass() const { return inRenderPass; }

        DkCmdBuf raw() const { return cmd; }

        // waits for whatever a copy could step on
        void prepare_copy(bool afterCopies);
        void upload(const GpuTexture& t, const rhi::TextureRegion& region, DkGpuAddr from);
        void download(const GpuTexture& t, const rhi::TextureRegion& region, DkGpuAddr to);
        void copy_memory(DkGpuAddr from, DkGpuAddr to, u64 size, bool afterCopies);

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

        void push_debug_group(const char*) override {}

        void pop_debug_group() override {}

    private:
        struct TextureSlot
        {
            u32 image = no_descriptor;
            u32 sampler = 0;
            rhi::TextureType type = rhi::TextureType::Tex2D;
        };

        struct BoundStage
        {
            std::array<DkBufExtents, DK_NUM_UNIFORM_BUFS> uniforms;
            std::array<DkBufExtents, DK_NUM_STORAGE_BUFS> storage;
            std::array<DkResHandle, DK_NUM_TEXTURE_BINDINGS> textures;
            std::array<DkResHandle, DK_NUM_IMAGE_BINDINGS> images;
        };

        void split_long_list();
        void prepare_work();
        void copy_outside_pass(const char* what) const;
        void apply_bindings(const std::vector<rhi::ShaderBinding>& bindings, DkStage first, DkStage last);
        bool prepare_draw();

        Deko3dDevice& dev;
        DkCmdBuf cmd = nullptr;

        bool inRenderPass = false, inComputePass = false;
        bool workPending = false; // drew or dispatched since the last barrier
        bool copyPending = false;
        u32 fullBarriers = 0; // since the last submit
        u32 passWidth = 0, passHeight = 0;
        bool passHasDepth = false;

        // ids and not pointers because making a pipeline can move the others
        rhi::PipelineId pipeline;
        rhi::ComputePipelineId computePipeline;
        bool pipelineDirty = true, bindingsDirty = true;

        std::array<DkBufExtents, DK_NUM_UNIFORM_BUFS> uniformSlots{};
        std::array<DkBufExtents, DK_NUM_STORAGE_BUFS> storageSlots{};
        std::array<TextureSlot, DK_NUM_TEXTURE_BINDINGS> textureSlots{};
        std::array<u32, DK_NUM_IMAGE_BINDINGS> imageSlots{};
        std::array<BoundStage, DkStage_Compute + 1> bound;

        DkBufExtents vertexBuffer{};
        DkGpuAddr indexBuffer = DK_GPU_ADDR_INVALID;
        DkIdxFormat indexFormat = DkIdxFormat_Uint32;
        bool vertexDirty = true, indexDirty = true;
    };

    class Deko3dDevice final : public rhi::Device
    {
    public:
        explicit Deko3dDevice(const rhi::DeviceDesc& desc);
        ~Deko3dDevice() override;

        rhi::Backend backend() const override { return rhi::Backend::Deko3d; }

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

        rhi::ShaderId create_shader(const rhi::ShaderDesc& desc, rhi::ShaderReflection& reflection) override;
        void destroy(rhi::ShaderId shader) override;
        rhi::PipelineId create_pipeline(const rhi::GraphicsPipelineDesc& desc) override;
        void destroy(rhi::PipelineId pipeline) override;
        rhi::ComputePipelineId create_pipeline(const rhi::ComputePipelineDesc& desc) override;
        void destroy(rhi::ComputePipelineId pipeline) override;

        rhi::TransientAlloc allocate_transient(std::uint64_t bytes, rhi::BufferUsage usage) override;

        u32 create_timestamp() override;
        void destroy_timestamp(u32 query) override;
        bool timestamp_value(u32 query, std::uint64_t& nanoseconds) override;
        std::uint64_t memory_used() const override;

        rhi::CommandBuffer& commands() override { return cmd; }

        rhi::TextureId swapchain_texture() override;
        void resize(u32 width, u32 height) override;
        void submit() override;
        void present() override;
        void wait_idle() override;

        std::uint64_t frame_serial() const override { return serial; }

        std::uint64_t completed_serial() override;

        void imgui_new_frame() override;
        void imgui_render(rhi::TextureId target) override;
        std::uint64_t imgui_texture(rhi::TextureId texture) override;

        GpuBuffer& buffer(rhi::BufferId id) { return buffers.at(id); }

        GpuTexture& texture(rhi::TextureId id) { return textures.at(id); }

        const GpuSampler* sampler(rhi::SamplerId id) { return samplers.get(id); }

        const GpuPipeline* pipeline(rhi::PipelineId id) { return pipelines.get(id); }

        const GpuComputePipeline* compute_pipeline(rhi::ComputePipelineId id) { return computePipelines.get(id); }

        // memory the GPU reads once and which goes away with the frame
        Allocation staging(u64 bytes);

        DkGpuAddr empty_buffer() const { return emptyBuffer.gpu; }

        DkGpuAddr empty_attribute() const { return emptyBuffer.gpu + DK_UNIFORM_BUF_MAX_SIZE; }

        u32 empty_image(rhi::TextureType type) const { return emptyImages[size_t(type)]; }

        u32 empty_storage_image() const { return emptyStorageImage; }

        void check_queue() const;
        void bind_descriptor_sets(DkCmdBuf list) const;
        DkGpuAddr timestamp_address(u32 query) const;

    private:
        struct TransientChunk
        {
            rhi::BufferId buffer;
            byte* cpu = nullptr;
            u64 capacity = 0, used = 0;
        };

        struct Frame
        {
            DkFence fence{};
            u64 serial = 0; // 0 while nothing was sent with this fence
            std::vector<Allocation> commandMemory;
            size_t commandUsed = 0;
            std::vector<TransientChunk> chunks;
        };

        struct Retired
        {
            u64 serial;
            std::function<void()> release;
        };

        static void add_command_memory(void* self, DkCmdBuf list, size_t minimum);

        void begin_frame();
        void commit();
        void commit_and_wait();
        void restart_commands();
        void retire(std::function<void()> release);
        void collect(u64 finished);
        void add_chunk(Frame& frame, u64 bytes);
        void release(GpuTexture& t);
        u32 take_image_descriptor();
        u32 add_sampler(const rhi::SamplerDesc& desc);
        std::shared_ptr<ShaderCode> load_shader(std::span<const std::span<const byte>> stages, bool compute);
        void create_swapchain(u32 width, u32 height);
        void destroy_swapchain();
        void imgui_update_texture(ImTextureData& t);
        void imgui_draw(ImDrawData& data);

        DkDevice device = nullptr;
        DkQueue queue = nullptr;
        DkCmdBuf list = nullptr;
        rhi::DeviceCaps deviceCaps;
        bool vsync = true;

        std::unique_ptr<Heap> imageHeap, dataHeap, codeHeap, commandHeap;

        rhi::Pool<GpuBuffer, rhi::BufferId> buffers;
        rhi::Pool<GpuTexture, rhi::TextureId> textures;
        rhi::Pool<GpuSampler, rhi::SamplerId> samplers;
        rhi::Pool<GpuShader, rhi::ShaderId> shaders;
        rhi::Pool<GpuPipeline, rhi::PipelineId> pipelines;
        rhi::Pool<GpuComputePipeline, rhi::ComputePipelineId> computePipelines;

        Allocation imageDescriptors, samplerDescriptors;
        std::vector<u32> freeImageDescriptors, freeSamplerDescriptors;

        Allocation emptyBuffer;
        std::array<u32, 3> emptyImages{};
        u32 emptyStorageImage = 0;

        Deko3dCommandBuffer cmd{*this};
        std::vector<Frame> frames;
        size_t frameIndex = 0;
        u64 serial = 1, completed = 0;
        std::vector<Retired> retired;
        u64 stagingPending = 0; // upload bytes waiting for the frame to end

        Allocation timestamps;
        std::vector<u32> freeTimestamps;

        DkSwapchain swapchain = nullptr;
        std::array<DkImage, 3> swapchainImages{}; // the swapchain points at these so they cant move
        std::array<Allocation, 3> swapchainMemory{};
        std::array<rhi::TextureId, 3> swapchainTextures{};
        int acquired = -1;
        u32 swapWidth = 0, swapHeight = 0;

        std::shared_ptr<ShaderCode> imguiShader;
    };
}
