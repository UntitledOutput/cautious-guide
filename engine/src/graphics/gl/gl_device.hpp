#pragma once

#include "graphics/gl/gl_shader_builder.hpp"
#include "graphics/rhi/rhi_device.hpp"
#include "graphics/rhi/rhi_pool.hpp"

#include <glad/glad.h>

#include <cstdint>
#include <deque>
#include <memory>
#include <utility>
#include <vector>

struct SDL_Window;

namespace graphics::gl
{
    struct FormatInfo
    {
        GLenum internal;
        GLenum format;
        GLenum type;
    };

    FormatInfo format_info(PixelFormat f);
    GLenum blend_factor(BlendFactor f);
    GLenum blend_op(BlendOp o);
    GLenum compare_op(rhi::CompareOp c);
    GLint wrap_mode(rhi::Wrap w);

    struct GlBuffer
    {
        GLuint name = 0;
        std::uint64_t size = 0;
        rhi::MemoryHint memory = rhi::MemoryHint::GpuOnly;
        int transientRing = -1;
        int transientChunk = -1;
        GLuint copy = 0;
        const byte* view = nullptr;
        bool changed = false;
        std::uint64_t copySerial = 0;
    };

    struct GlTexture
    {
        GLuint name = 0;
        GLenum target = GL_TEXTURE_2D;
        PixelFormat format = PixelFormat::None;
        rhi::TextureType type = rhi::TextureType::Tex2D;
        u32 width = 0, height = 0, mips = 1;
        bool swapchain = false;
    };

    struct GlSampler
    {
        GLuint name = 0;
    };

    struct GlShader
    {
        GLuint program = 0;
        bool compute = false;
    };

    struct GlPipeline
    {
        GLuint program = 0;
        GLuint vao = 0;
        u32 stride = 0;
        rhi::RasterState raster;
        rhi::DepthState depth;
        rhi::BlendState blend;
    };

    struct GlComputePipeline
    {
        GLuint program = 0;
    };

    struct GlState
    {
        bool blend = false;
        GLenum src = GL_ONE, dst = GL_ZERO, op = GL_FUNC_ADD;
        rhi::CullMode cull = rhi::CullMode::None;
        bool wireframe = false;
        bool depthBias = false;
        float biasConstant = 0.0f, biasSlope = 0.0f;
        bool depthTest = false;
        bool depthWrite = true;
        GLenum depthFunc = GL_LESS;
        bool scissor = false;
    };

    class GlDevice;

    class GlCommandBuffer final : public rhi::CommandBuffer
    {
    public:
        explicit GlCommandBuffer(GlDevice& device) : dev(device) {}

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

        void reset_state() { forceState = true; }

    private:
        void apply(const GlPipeline& p);
        void bind_geometry();

        GlDevice& dev;
        GlState state;
        bool forceState = true;
        const GlPipeline* pipeline = nullptr;
        GLuint program = 0;
        GLuint boundVao = 0;
        GLuint vertexBuffer = 0;
        std::uint64_t vertexOffset = 0;
        GLuint indexBuffer = 0;
        GLenum indexType = GL_UNSIGNED_INT;
        u32 indexSize = 4;
        GLuint geometryVao = 0, geometryVbo = 0, geometryIbo = 0;
        std::uint64_t geometryOffset = 0;
    };

    class GlDevice final : public rhi::Device
    {
    public:
        explicit GlDevice(const rhi::DeviceDesc& desc);
        ~GlDevice() override;

        rhi::Backend backend() const override { return rhi::Backend::OpenGL; }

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

        bool finishes_shaders_on_draw() const override { return true; }
        u32 shader_slots() const override { return builder->slots(); }

        std::string begin_shader(const rhi::ShaderDesc& desc) override { return builder->begin(desc); }

        bool shader_ready(const std::string& key) const override { return builder->ready(key); }

        rhi::ShaderBuildStats shader_stats() const override { return builder->stats(); }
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

        rhi::CommandBuffer& commands() override { return cmd; }

        rhi::TextureId swapchain_texture() override { return swapchain; }

        void resize(u32 width, u32 height) override;
        void submit() override;
        void present() override;
        void wait_idle() override;

        std::uint64_t frame_serial() const override { return serial; }

        std::uint64_t completed_serial() override;

        void imgui_new_frame() override;
        void imgui_render(rhi::TextureId target) override;
        std::uint64_t imgui_texture(rhi::TextureId texture) override;

        GlBuffer& buffer(rhi::BufferId id) { return buffers.at(id); }

        GlTexture& texture(rhi::TextureId id) { return textures.at(id); }

        GlSampler* sampler(rhi::SamplerId id) { return samplers.get(id); }

        GlPipeline& pipeline(rhi::PipelineId id) { return pipelines.at(id); }

        GlComputePipeline& compute_pipeline(rhi::ComputePipelineId id) { return computePipelines.at(id); }

        GLuint framebuffer(const rhi::RenderPassDesc& desc);
        GLuint framebuffer_for(const rhi::TextureRegion& region);
        void flush_transient(GlBuffer& b);
        void note_change(rhi::BufferId id, GlBuffer& b);

        u32 swapchain_width() const { return swapWidth; }

        u32 swapchain_height() const { return swapHeight; }

    private:
        struct TransientChunk
        {
            rhi::BufferId buffer;
            GLuint name = 0;
            std::uint64_t capacity = 0;
            std::uint64_t used = 0;
            std::uint64_t flushed = 0;
            std::unique_ptr<byte[]> staging;
        };

        struct FrameRing
        {
            std::vector<TransientChunk> chunks;
        };

        struct FramebufferEntry
        {
            std::vector<GLuint> key;
            GLuint fbo = 0;
        };

        void add_chunk(FrameRing& ring, std::uint64_t minBytes);
        void release_ring(FrameRing& ring);
        void copy_changed();
        void forget_framebuffers(GLuint texture);
        GLuint vertex_array(const rhi::VertexLayout& layout);

        SDL_Window* window = nullptr;
        void* context = nullptr;
        rhi::DeviceCaps deviceCaps;
        GlCommandBuffer cmd;
        std::unique_ptr<ShaderBuilder> builder;

        rhi::Pool<GlBuffer, rhi::BufferId> buffers;
        rhi::Pool<GlTexture, rhi::TextureId> textures;
        rhi::Pool<GlSampler, rhi::SamplerId> samplers;
        rhi::Pool<GlShader, rhi::ShaderId> shaders;
        rhi::Pool<GlPipeline, rhi::PipelineId> pipelines;
        rhi::Pool<GlComputePipeline, rhi::ComputePipelineId> computePipelines;

        std::vector<std::pair<rhi::VertexLayout, GLuint>> vertexArrays;
        std::vector<FramebufferEntry> framebuffers;
        std::vector<FrameRing> rings;
        std::vector<rhi::BufferId> changed;
        u32 ringIndex = 0;
        std::deque<std::pair<std::uint64_t, GLsync>> fences;
        std::uint64_t serial = 1;
        std::uint64_t completed = 0;
        rhi::TextureId swapchain;
        u32 swapWidth = 0, swapHeight = 0;
        bool imguiReady = false;
    };

    rhi::ShaderReflection reflect_program(GLuint program, bool compute);
}
