#pragma once

#include "graphics/rhi/rhi_types.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>

struct SDL_Window;

namespace graphics::rhi
{
    class CommandBuffer
    {
    public:
        virtual ~CommandBuffer() = default;

        virtual void begin_render_pass(const RenderPassDesc& desc) = 0;
        virtual void end_render_pass() = 0;
        virtual void begin_compute_pass(const char* label) = 0;
        virtual void end_compute_pass() = 0;

        virtual void set_pipeline(PipelineId pipeline) = 0;
        virtual void set_compute_pipeline(ComputePipelineId pipeline) = 0;

        virtual void bind_uniform_buffer(u32 slot, BufferId buffer, std::uint64_t offset, std::uint64_t size) = 0;
        virtual void bind_storage_buffer(u32 slot, BufferId buffer, std::uint64_t offset, std::uint64_t size) = 0;
        virtual void bind_texture(u32 slot, TextureId texture, SamplerId sampler, u32 samplerSlot) = 0;
        virtual void bind_sampler(u32 slot, SamplerId sampler) = 0;
        virtual void bind_storage_image(u32 slot, TextureId texture, Access access) = 0;

        virtual void set_vertex_buffer(BufferId buffer, std::uint64_t offset) = 0;
        virtual void set_index_buffer(BufferId buffer, IndexType type) = 0;
        virtual void set_viewport(int x, int y, int width, int height) = 0;
        virtual void set_scissor(bool enabled, int x, int y, int width, int height) = 0;

        virtual void draw(u32 vertexCount, u32 instanceCount, u32 firstVertex) = 0;
        virtual void draw_indexed(u32 indexCount, u32 instanceCount, u32 firstIndex, int baseVertex) = 0;
        virtual void dispatch(u32 x, u32 y, u32 z) = 0;

        virtual void barrier(Barrier scopes) = 0;

        virtual void copy_buffer(BufferId src, std::uint64_t srcOffset, BufferId dst, std::uint64_t dstOffset,
                                 std::uint64_t size) = 0;
        virtual void fill_buffer(BufferId buffer, std::uint64_t offset, std::uint64_t size, u8 value) = 0;
        virtual void copy_texture(const TextureRegion& src, const TextureRegion& dst) = 0;
        virtual void blit_texture(const TextureRegion& src, const TextureRegion& dst, Filter filter) = 0;
        virtual void copy_texture_to_buffer(const TextureRegion& src, BufferId dst, std::uint64_t dstOffset) = 0;
        virtual void generate_mipmaps(TextureId texture) = 0;

        virtual void write_timestamp(u32 query) = 0;
        virtual void push_debug_group(const char* label) = 0;
        virtual void pop_debug_group() = 0;
    };

    struct ShaderBuildStats
    {
        u32 loaded = 0;
        u32 compiled = 0;
        float seconds = 0.0f;
    };

    struct DeviceDesc
    {
        Backend backend = Backend::Auto;
        SDL_Window* window = nullptr;
        int gpuPreference = 0;
        bool vsync = true;
        u32 framesInFlight = 3;
        bool debug = false;
        bool headless = false;
        std::filesystem::path shaderCache;
        bool parallelShaders = true;
    };

    class Device
    {
    public:
        virtual ~Device() = default;

        static std::unique_ptr<Device> create(const DeviceDesc& desc);
        static Backend resolve(Backend requested);
        static bool available(Backend backend);

        virtual Backend backend() const = 0;
        virtual const DeviceCaps& caps() const = 0;

        virtual BufferId create_buffer(const BufferDesc& desc, std::span<const byte> initialData = {}) = 0;
        virtual void destroy(BufferId buffer) = 0;
        virtual void update_buffer(BufferId buffer, std::uint64_t offset, std::span<const byte> data) = 0;
        virtual void read_buffer(BufferId buffer, std::uint64_t offset, std::span<byte> out) = 0;
        virtual const byte* mapped(BufferId buffer) = 0;

        virtual TextureId create_texture(const TextureDesc& desc) = 0;
        virtual void destroy(TextureId texture) = 0;
        virtual void upload_texture(TextureId texture, u32 slice, u32 mip, std::span<const byte> pixels) = 0;
        virtual void read_texture(TextureId texture, u32 slice, u32 mip, std::span<byte> out) = 0;

        virtual SamplerId create_sampler(const SamplerDesc& desc) = 0;
        virtual void destroy(SamplerId sampler) = 0;

        virtual bool primes_shaders() const { return false; }
        virtual void prime_shader(const ShaderDesc&) {}

        virtual bool finishes_shaders_on_draw() const { return false; }

        virtual u32 shader_slots() const { return 1; }

        virtual std::string begin_shader(const ShaderDesc&) { return {}; }

        virtual bool shader_ready(const std::string&) const { return true; }

        virtual ShaderBuildStats shader_stats() const { return {}; }
        virtual ShaderId create_shader(const ShaderDesc& desc, ShaderReflection& reflection) = 0;
        virtual void destroy(ShaderId shader) = 0;
        virtual PipelineId create_pipeline(const GraphicsPipelineDesc& desc) = 0;
        virtual void create_pipelines(std::span<const GraphicsPipelineDesc> descs, std::span<PipelineId> ids)
        {
            for (size_t i = 0; i < descs.size(); ++i)
                ids[i] = create_pipeline(descs[i]);
        }
        virtual void destroy(PipelineId pipeline) = 0;
        virtual ComputePipelineId create_pipeline(const ComputePipelineDesc& desc) = 0;
        virtual void destroy(ComputePipelineId pipeline) = 0;

        virtual TransientAlloc allocate_transient(std::uint64_t bytes, BufferUsage usage) = 0;

        virtual u32 create_timestamp() = 0;
        virtual void destroy_timestamp(u32 query) = 0;
        virtual bool timestamp_value(u32 query, std::uint64_t& nanoseconds) = 0;

        virtual std::uint64_t memory_used() const { return 0; } // bytes and 0 when it cant tell

        virtual CommandBuffer& commands() = 0;
        virtual TextureId swapchain_texture() = 0;
        virtual void resize(u32 width, u32 height) = 0;
        virtual void submit() = 0;
        virtual void present() = 0;
        virtual void wait_idle() = 0;

        virtual std::uint64_t frame_serial() const = 0;
        virtual std::uint64_t completed_serial() = 0;

        virtual void imgui_new_frame() = 0;
        virtual void imgui_render(TextureId target) = 0;
        virtual std::uint64_t imgui_texture(TextureId texture) = 0;
    };
}
