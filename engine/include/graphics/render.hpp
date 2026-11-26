#pragma once

#include "capture/video_recorder.hpp"
#include "graphics/camera.hpp"
#include "graphics/material.hpp"
#include "graphics/render_target.hpp"
#include "graphics/render_types.hpp"
#include "graphics/scene_lighting.hpp"
#include "graphics/texture.hpp"
#include "graphics/vertex.hpp"

#include <chrono>
#include <cstdint>
#include <cstring>
#include <functional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace graphics
{
    struct RenderConfiguration
    {
        u32 maxDrawCalls = UINT32_MAX;
        u32 maxMaterials = UINT32_MAX;
    };

    class RenderMgr
    {
    public:
        explicit RenderMgr(const RenderConfiguration& cfg);
        ~RenderMgr();
        RenderMgr(const RenderMgr&) = delete;
        RenderMgr& operator=(const RenderMgr&) = delete;

        template <typename T>
        void set_material_param(MaterialHandle h, std::string_view name, const T& value)
        {
            Material& m = materials[h];
            const auto& params = shaders[m.shader].layout.params;
            auto it = params.find(std::string(name));
            if (it == params.end())
                return;
            if (sizeof(T) > it->second.size)
                throw std::runtime_error("param type doesn't match the shader");

            std::memcpy(m.params.data() + it->second.offset, &value, sizeof(T));
            m.dirty = true;
        }

        void set_material_texture(MaterialHandle h, std::string_view sampler, TextureHandle texture)
        {
            Material& m = materials[h];
            const auto& samplers = shaders[m.shader].layout.samplers;
            if (auto it = samplers.find(std::string(sampler)); it != samplers.end())
                m.textures[it->second] = texture;
        }

        void set_material_render_params(MaterialHandle h, RenderState state)
        {
            Material& m = materials[h];

            m.state = state;
        }

        void set_shadow_material(MaterialHandle h) { shadowMaterial = h; }

        int material_int(MaterialHandle h, std::string_view name) const;

        void set_exposure_shaders(ShaderHandle lum, ShaderHandle adapt)
        {
            postLum = lum;
            postAdapt = adapt;
        }

        void set_post_shaders(ShaderHandle bright, ShaderHandle blur, ShaderHandle composite);

        PostSettings& post_settings() { return post_; }

        VideoRecorder& video_recorder() { return video; }

        void set_camera(const CameraData& cam) { camera_ = cam; }

        const CameraData& camera() const { return camera_; }

        math::vec2 ui_canvas() const { return uiCanvas; }

        u32 push_joints(std::span<const math::mat4> joints);

        ShaderHandle create_shader(const ShaderDescriptor& descriptor);
        MaterialHandle create_material(const ShaderHandle& shader);
        MaterialHandle clone_material(MaterialHandle src);
        MeshHandle create_mesh(const MeshDescriptor& descriptor);
        TextureHandle create_texture(const TextureDescriptor& descriptor);
        TextureHandle create_cubemap(int size);
        TextureHandle create_cubemap(int size, std::span<const std::vector<byte>> faceLevels);
        void capture_cubemap(TextureHandle cube, math::vec3 position, float zNear, float zFar,
                             const std::function<void()>& submit);
        void set_global_texture(std::string_view sampler, TextureHandle texture);

        void destroy_texture(TextureHandle h);
        void destroy_render_target(RenderTargetHandle h);
        void destroy_buffer(BufferHandle h);
        void destroy_material(MaterialHandle h);
        void destroy_mesh(MeshHandle h);

        void read_texture(TextureHandle h, u32 format, u32 type, std::span<byte> out);

        std::uint64_t frame_serial() const { return frameSerial; }
        bool frame_complete(std::uint64_t serial);

        bool texture_alive(TextureHandle h) const { return h < textures.size() && textures[h].handle != 0; }

        u32 texture_count() const { return u32(textures.size()); }

        u32 native_texture(TextureHandle h) const
        {
            constexpr u32 gl_texture_2d = 0x0DE1;
            return h < textures.size() && textures[h].target == gl_texture_2d ? textures[h].handle : 0;
        }

        void render_shadow_map(RenderTargetHandle target, const CameraData& lightView,
                               const std::function<void()>& submit);
        RenderTargetHandle create_render_target(const RenderTargetDescriptor& descriptor);

        TextureHandle render_target_texture(RenderTargetHandle h, u32 attachment = 0) const
        {
            return targets[h].colors[attachment];
        }

        TextureHandle render_target_depth(RenderTargetHandle h) const { return targets[h].depth; }

        BufferHandle create_buffer(const BufferDescriptor& descriptor);
        void update_buffer(BufferHandle h, size_t offset, std::span<const byte> data);
        void resize_buffer(BufferHandle h, size_t newSize);
        void read_buffer(BufferHandle h, size_t offset, std::span<byte> out);

        size_t buffer_size(BufferHandle h) const { return buffers[h].size; }

        ComputeShaderHandle create_compute_shader(const ComputeShaderDescriptor& descriptor);
        ComputeDispatch make_dispatch(ComputeShaderHandle shader) const;
        DispatchSize groups_for(ComputeShaderHandle shader, u32 x, u32 y = 1, u32 z = 1) const;
        void set_dispatch_buffer(ComputeDispatch& d, std::string_view block, BufferHandle buffer, Access access);
        void set_dispatch_image(ComputeDispatch& d, std::string_view image, TextureHandle texture, Access access);
        void submit_dispatch(ComputeDispatch dispatch);

        template <typename T>
        void set_dispatch_param(ComputeDispatch& d, std::string_view name, const T& value)
        {
            const auto& params = compute_shaders[d.shader].layout.params;
            auto it = params.find(std::string(name));
            if (it == params.end())
                return;
            if (sizeof(T) > it->second.size)
                throw std::runtime_error("param type doesn't match the shader");
            std::memcpy(d.params.data() + it->second.offset, &value, sizeof(T));
        }

        void set_scene_lighting(const SceneLighting& l) { lighting_ = l; }

        const SceneLighting& scene_lighting() const { return lighting_; }

        void submit_draw_call(const DrawCall& drawCall);

        void screenshot(std::string filename);

        void request_screenshot(std::string filename) { pendingScreenshot = std::move(filename); }

        void flush();

        bool reload_shader(ShaderHandle h, const ShaderDescriptor& descriptor, std::string* error = nullptr);
        bool reload_compute_shader(ComputeShaderHandle h, const ComputeShaderDescriptor& descriptor,
                                   std::string* error = nullptr);

        void set_ui_shader(ShaderHandle s) { uiShader = s; }
        void set_ui_canvas(math::vec2 size) { uiCanvas = size; }
        void submit_ui_quad(const std::array<UiVertex, 4>& quad, const UiDrawState& state);

        TextureHandle white_texture() const { return whiteTexture; }

        TextureHandle black_texture() const { return blackTexture; }

        TextureHandle normal_texture() const { return normalTexture; }

        TextureHandle scene_color_texture() const { return sceneColorTexture; }

        TextureHandle default_texture(std::string_view sampler) const;

        u32 draw_call_count() const { return drawCalls.size(); }

        void set_culling(bool enabled) { cullEnabled = enabled; }

        bool culling() const { return cullEnabled; }

        void set_culling_frozen(bool frozen) { cullFrozen = frozen; }

        bool culling_frozen() const { return cullFrozen; }

        u32 culled_count() const { return culledLastFrame; }

    private:
        struct PoolRange
        {
            u32 first = 0, count = 0;
        };

        struct FormatPool
        {
            u32 vao = 0, vbo = 0, ibo = 0;
            u32 vertexCt = 0, indexCt = 0;
            u32 vertexCap = 0, indexCap = 0;
            std::vector<PoolRange> freeVertices, freeIndices;
        };

        struct GpuMesh
        {
            VertexFormat fmt;
            u32 base_vtx, first_idx, idx;
            math::vec3 boundsMin, boundsMax;
            u32 vtxCount = 0;
            bool alive = true;
        };

        static bool acquire_range(std::vector<PoolRange>& ranges, u32 count, u32& first);
        static void release_range(std::vector<PoolRange>& ranges, u32& end, u32 first, u32 count);

        TextureHandle store_texture(GpuTexture&& texture);
        bool builtin_texture(TextureHandle h) const;

        int offscreenDepth = 0;
        std::uint64_t frameSerial = 1;
        std::vector<std::pair<std::uint64_t, void*>> frameFences;

        std::vector<TextureHandle> freeTextures;
        std::vector<RenderTargetHandle> freeTargets;
        std::vector<BufferHandle> freeBuffers;
        std::vector<MaterialHandle> freeMaterials;
        std::vector<MeshHandle> freeMeshes;

        struct GpuBuffer
        {
            u32 handle = 0;
            size_t size = 0;
            BufferUsage usage = BufferUsage::None;
        };

        struct UiBatch
        {
            UiDrawState state;
            u32 first = 0, count = 0;
        };
        std::vector<UiVertex> uiVertices;
        std::vector<UiBatch> uiBatches;
        ShaderHandle uiShader = invalid_handle;
        math::vec2 uiCanvas{1280, 720};
        u32 uiVao = 0, uiVbo = 0;
        size_t uiVboCap = 0;
        void render_ui(const int* vp);

        void run_dispatches();

        std::string pendingScreenshot;

        std::vector<GpuBuffer> buffers;
        std::vector<GpuShader> compute_shaders;
        std::vector<ComputeDispatch> dispatches;

        u32 computeParamsBuffer = 0;
        u32 computeParamsCap = 0;
        std::vector<byte> computeParamsStaging;
        DispatchSize maxGroups{};

        SceneLighting lighting_{};
        u32 sceneBuffer = 0;
        MaterialHandle shadowMaterial = invalid_handle;

        TextureHandle sceneColorTexture = 0;
        int sceneColorW = 0, sceneColorH = 0;
        PostSettings post_{};
        ShaderHandle postBright = invalid_handle;
        ShaderHandle postBlur = invalid_handle;
        ShaderHandle postComposite = invalid_handle;
        ShaderHandle postLum = invalid_handle;
        ShaderHandle postAdapt = invalid_handle;
        RenderTargetHandle lum64 = invalid_handle, lum16 = invalid_handle, lum4 = invalid_handle, lum1 = invalid_handle;
        RenderTargetHandle expA = invalid_handle, expB = invalid_handle;
        bool expFlip = false;
        bool expReset = true;
        std::chrono::steady_clock::time_point lastPostTime{};
        u32 postVao = 0;
        RenderTargetHandle hdrTarget = invalid_handle;
        RenderTargetHandle bloomA = invalid_handle, bloomB = invalid_handle;
        RenderTargetHandle dofA = invalid_handle, dofB = invalid_handle;
        int postW = 0, postH = 0;
        bool postActive = false;
        u32 sceneColorFormat = 0;
        void ensure_post_targets(int w, int h);
        void bind_main_target(const int* vp);
        void run_post(const int* vp);
        void copy_scene_color(int x, int y, int w, int h, u32 internalFormat);

        FormatPool& get_pool(VertexFormat fmt);

        void upload_materials();
        void cull_draw_calls();

        bool cullEnabled = true;
        bool cullFrozen = false;
        bool cullOffscreen = false;
        u32 cullPlaneCount = 6;
        u32 culledLastFrame = 0;
        Frustum frozenFrustum{};

        RenderConfiguration cfg;

        u32 materialBuffer = 0;
        u32 materialStride = 256;
        u32 materialCap = 0;

        u32 jointBuffer = 0;
        u32 jointCap = 0;
        std::vector<math::mat4> jointStaging;

        std::vector<DrawCall> drawCalls;
        std::vector<GpuMesh> meshes;
        std::vector<Material> materials;
        std::vector<GpuShader> shaders;
        std::vector<GpuTexture> textures;
        std::vector<GpuRenderTarget> targets;
        std::unordered_map<std::string, TextureHandle> globalTextures;
        RenderTargetHandle cubeCaptureTarget = invalid_handle;
        int cubeCaptureSize = 0;
        TextureHandle blackCube = 0;

        TextureHandle whiteTexture = 0, blackTexture = 0, normalTexture = 0;

        std::unordered_map<VertexFormat, FormatPool> pools;

        CameraData camera_{};
        u32 cameraBuffer = 0;
        u32 objectBuffer = 0;
        u32 objectCap = 0;
        std::vector<byte> objectStaging;

        VideoRecorder video;
    };
}
