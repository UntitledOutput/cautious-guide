#pragma once

#include "capture/video_recorder.hpp"
#include "graphics/camera.hpp"
#include "graphics/material.hpp"
#include "graphics/post_settings.hpp"
#include "graphics/render_target.hpp"
#include "graphics/render_types.hpp"
#include "graphics/rhi/rhi_device.hpp"
#include "graphics/scene_uniforms.hpp"
#include "graphics/texture.hpp"
#include "graphics/vertex.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

class Window;

namespace shaderc
{
    struct Program;
}

namespace graphics
{
    struct RenderConfiguration
    {
        u32 maxDrawCalls = UINT32_MAX;
        u32 maxMaterials = UINT32_MAX;
        rhi::Backend backend = rhi::Backend::Auto;
        int gpuPreference = 0;
        u32 framesInFlight = 3;
        bool vsync = true;
        std::filesystem::path shaderCache;
        bool parallelShaders = true;
        bool checkData = false; // reads geometry and bones back from the GPU and logs what differs
    };

    struct RadialBlur
    {
        math::vec2 center{0.0f, 0.0f};
        math::vec2 radius{1.0f, 1.0f};
        int samples = 8;
        float strength = 0.2f;
        float resolution = 0.5f;
        math::vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
        math::vec4 rings{1.0f, 1.0f, 1.0f, 1.0f};
        BlendMode blend = BlendMode::Alpha;
    };

    struct PostDraw
    {
        ShaderHandle shader = invalid_handle;
        TextureHandle texture = invalid_handle;
        u32 vertexCount = 0;
        std::vector<math::vec4> params;
    };

    class RenderMgr
    {
    public:
        RenderMgr(const RenderConfiguration& cfg, Window& window);
        ~RenderMgr();
        RenderMgr(const RenderMgr&) = delete;
        RenderMgr& operator=(const RenderMgr&) = delete;

        template <typename T>
        void set_material_param(MaterialHandle h, std::string_view name, const T& value)
        {
            Material& m = materials[h];
            const auto& params = shaders[m.shader].layout.params;
            auto it = params.find(name);
            if (it == params.end())
            {
                if constexpr (std::is_same_v<T, float> || std::is_same_v<T, math::vec2> ||
                              std::is_same_v<T, math::vec3> || std::is_same_v<T, math::vec4>)
                    if (onStorageParam && m.storage != invalid_handle)
                        onStorageParam(h, name,
                                       {reinterpret_cast<const float*>(&value), sizeof(T) / sizeof(float)});
                return;
            }
            if (sizeof(T) > it->second.size)
                throw std::runtime_error("param type doesn't match the shader");

            byte* dst = m.params.data() + it->second.offset;
            if (std::memcmp(dst, &value, sizeof(T)) == 0)
                return;
            std::memcpy(dst, &value, sizeof(T));
            m.dirty = true;
        }

        void set_material_texture(MaterialHandle h, std::string_view sampler, TextureHandle texture)
        {
            Material& m = materials[h];
            const auto& samplers = shaders[m.shader].layout.samplers;
            if (auto it = samplers.find(sampler); it != samplers.end())
                m.textures[it->second] = texture;
        }

        void set_material_render_params(MaterialHandle h, RenderState state)
        {
            Material& m = materials[h];

            m.state = state;
        }

        std::function<void(MaterialHandle, std::string_view, std::span<const float>)> onStorageParam;

        void set_material_visible(MaterialHandle h, bool visible) { materials[h].visible = visible; }
        void set_material_storage(MaterialHandle h, BufferHandle buffer) { materials[h].storage = buffer; }
        BufferHandle material_storage(MaterialHandle h) const
        {
            return material_alive(h) ? materials[h].storage : invalid_handle;
        }

        void set_shadow_material(MaterialHandle h) { shadowMaterial = h; }

        // draws the depth of this shader first so hidden pixels never run it
        void set_depth_first(ShaderHandle h) { depthFirstShader = h; }

        // draws with a smaller copy of the shader while all of these params have these values
        // the first one that fits is used and both need the same param block
        void add_smaller_shader(ShaderHandle full, ShaderHandle smaller, std::vector<std::pair<std::string, int>> when,
                                bool onlyShadows = false)
        {
            smallerShaders.push_back({full, smaller, std::move(when), onlyShadows});
        }

        int material_int(MaterialHandle h, std::string_view name) const;

        bool material_alive(MaterialHandle h) const { return h < materials.size() && materials[h].alive; }

        const ShaderLayout* material_layout(MaterialHandle h) const
        {
            return material_alive(h) && materials[h].shader < shaders.size() ? &shaders[materials[h].shader].layout
                                                                               : nullptr;
        }

        std::span<const byte> material_params(MaterialHandle h) const
        {
            return material_alive(h) ? std::span<const byte>(materials[h].params) : std::span<const byte>{};
        }

        std::span<const u32> material_textures(MaterialHandle h) const
        {
            return material_alive(h) ? std::span<const u32>(materials[h].textures) : std::span<const u32>{};
        }

        RenderState material_state(MaterialHandle h) const
        {
            return material_alive(h) ? materials[h].state : RenderState{};
        }

        void set_material_raw(MaterialHandle h, u32 offset, std::span<const byte> bytes)
        {
            Material& m = materials[h];
            if (size_t(offset) + bytes.size() > m.params.size())
                return;
            if (std::memcmp(m.params.data() + offset, bytes.data(), bytes.size()) == 0)
                return;
            std::memcpy(m.params.data() + offset, bytes.data(), bytes.size());
            m.dirty = true;
        }

        bool texture_size(TextureHandle h, int& width, int& height) const
        {
            if (!texture_alive(h))
                return false;
            width = textures[h].width;
            height = textures[h].height;
            return true;
        }

        void set_exposure_shaders(ShaderHandle lum, ShaderHandle adapt)
        {
            postLum = lum;
            postAdapt = adapt;
        }

        void set_dof_shaders(ShaderHandle half, ShaderHandle mix)
        {
            postDofHalf = half;
            postDof = mix;
        }

        void set_radial_blur_shaders(ShaderHandle blur, ShaderHandle disc)
        {
            postRadialBlur = blur;
            postRadialDisc = disc;
        }

        void set_bloom_shaders(ShaderHandle blur, ShaderHandle mix)
        {
            postBloomBlur = blur;
            postBloomMix = mix;
        }

        void set_star_shaders(ShaderHandle mask, ShaderHandle smooth, ShaderHandle blur)
        {
            postStarMask = mask;
            postStarSmooth = smooth;
            postStarBlur = blur;
        }

        void set_post_shaders(ShaderHandle bright, ShaderHandle blur, ShaderHandle composite);

        PostSettings& post_settings() { return post_; }

        void submit_post_draw(PostDraw draw) { postDraws.push_back(std::move(draw)); }

        void submit_radial_blur(const RadialBlur& blur)
        {
            if (offscreenDepth == 0)
                radialBlurs.push_back(blur);
        }

        void capture_frame(RenderTargetHandle target) { frameCapture = target; }
        bool frame_captured() const { return frameCapture == invalid_handle; }

        VideoRecorder& video_recorder() { return video; }

        void set_camera(const CameraData& cam) { camera_ = cam; }

        const CameraData& camera() const { return camera_; }

        math::vec2 ui_canvas() const { return uiCanvas; }

        void set_present_view(const PresentView& v) { presentView = v; }
        const PresentView& present_view() const { return presentView; }

        u32 push_joints(std::span<const math::mat4> joints);

        ShaderHandle create_shader(const ShaderDescriptor& descriptor);
        u32 shader_slots() const;
        u32 begin_shader(const ShaderDescriptor& descriptor);
        bool shader_ready(u32 build);
        ShaderHandle finish_shader(u32 build);

        rhi::ShaderBuildStats shader_stats() const { return device->shader_stats(); }
        void prime_shaders(std::span<const ShaderDescriptor> descriptors);
        void prepare_draws(std::span<const DrawCall> draws);
        bool warms_draws() const { return device->finishes_shaders_on_draw(); }
        void warm_draw(DrawCall draw);
        MaterialHandle create_material(const ShaderHandle& shader);
        MaterialHandle clone_material(MaterialHandle src);
        MeshHandle create_mesh(const MeshDescriptor& descriptor);
        TextureHandle create_texture(const TextureDescriptor& descriptor);
        void update_texture(TextureHandle h, std::span<const byte> pixels);
        TextureHandle create_texture_array(int width, int height, std::span<const std::vector<byte>> layers,
                                           PixelFormat format = PixelFormat::RGBA8);
        TextureHandle create_cubemap(int size);
        TextureHandle create_cubemap(int size, std::span<const std::vector<byte>> faceLevels,
                                     PixelFormat format = PixelFormat::RGBA8);
        void update_cubemap(TextureHandle h, std::span<const std::vector<byte>> faceLevels);
        void capture_cubemap(TextureHandle cube, math::vec3 position, float zNear, float zFar,
                             const std::function<void()>& submit);
        void blur_cubemap_mips(TextureHandle cube, ShaderHandle shader);
        void remap_cubemap(TextureHandle source, TextureHandle cube, ShaderHandle shader, const math::vec4& params);
        void set_global_texture(std::string_view sampler, TextureHandle texture);

        void destroy_texture(TextureHandle h);
        void destroy_render_target(RenderTargetHandle h);
        void destroy_buffer(BufferHandle h);
        void destroy_material(MaterialHandle h);
        void destroy_mesh(MeshHandle h);

        void read_texture(TextureHandle h, std::span<byte> out);
        void read_texture(TextureHandle h, u32 slice, u32 mip, std::span<byte> out);
        PixelFormat texture_format(TextureHandle h) const
        {
            return texture_alive(h) ? textures[h].format : PixelFormat::None;
        }
        bool read_backbuffer_scaled(int width, int height, std::span<byte> rgba);

        std::uint64_t frame_serial() const { return device->frame_serial(); }

        bool frame_complete(std::uint64_t serial);

        bool texture_alive(TextureHandle h) const { return h < textures.size() && bool(textures[h].id); }

        u32 texture_count() const { return u32(textures.size()); }

        std::uint64_t imgui_texture(TextureHandle h) const;

        void render_imgui();
        void present();

        const std::string& device_name() const { return device->caps().name; }

        u64 memory_used() const { return device->memory_used(); }

        rhi::Backend backend() const { return device->backend(); }

        void render_shadow_map(RenderTargetHandle target, const CameraData& lightView,
                               const std::function<void()>& submit, const ShadowPassOptions& options = {});
        void filter_texture(TextureHandle source, RenderTargetHandle target, ShaderHandle shader,
                            const math::vec4& params);
        RenderTargetHandle create_render_target(const RenderTargetDescriptor& descriptor);

        TextureHandle render_target_texture(RenderTargetHandle h, u32 attachment = 0) const
        {
            return targets[h].colors[attachment];
        }

        std::pair<math::vec3, math::vec3> mesh_bounds(MeshHandle h) const
        {
            return {meshes[h].boundsMin, meshes[h].boundsMax};
        }
        TextureHandle render_target_depth(RenderTargetHandle h) const { return targets[h].depth; }
        void backbuffer_size(int& width, int& height) const
        {
            width = backbufferW;
            height = backbufferH;
        }
        void render_with_material(RenderTargetHandle target, MaterialHandle material, const std::function<void()>& submit,
                                  bool flipY = false, const CameraData* camera = nullptr, bool keepBlended = false);
        void copy_texture_to_slice(TextureHandle src, TextureHandle dst, u32 slice);

        BufferHandle create_buffer(const BufferDescriptor& descriptor);
        void update_buffer(BufferHandle h, size_t offset, std::span<const byte> data);
        void set_global_storage(std::string_view block, BufferHandle buffer);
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
            auto it = params.find(name);
            if (it == params.end())
                return;
            if (sizeof(T) > it->second.size)
                throw std::runtime_error("param type doesn't match the shader");
            std::memcpy(d.params.data() + it->second.offset, &value, sizeof(T));
        }

        void set_scene_uniforms(std::span<const byte> data) { sceneUniforms.assign(data.begin(), data.end()); }

        std::span<const byte> scene_uniforms() const { return sceneUniforms; }

        void set_scene_uniform_patch(SceneUniformPatch patch) { sceneUniformPatch = std::move(patch); }

        void submit_draw_call(const DrawCall& drawCall);

        void screenshot(std::string filename);

        void request_screenshot(std::string filename, int width = 0, int height = 0)
        {
            pendingScreenshot = std::move(filename);
            captureW = width;
            captureH = height;
        }

        void request_editor_screenshot(std::string filename) { pendingEditorScreenshot = std::move(filename); }

        bool screenshot_pending() const { return !pendingScreenshot.empty() || !pendingEditorScreenshot.empty(); }

        void flush();

        bool reload_shader(ShaderHandle h, const ShaderDescriptor& descriptor, std::string* error = nullptr);
        bool reload_compute_shader(ComputeShaderHandle h, const ComputeShaderDescriptor& descriptor,
                                   std::string* error = nullptr);

        struct ShaderError
        {
            std::string program;
            std::string log;
        };

        void update_shaders(float dt);

        const std::vector<ShaderError>& shader_errors() const { return shaderErrors; }

        bool shader_hot_reload() const;

        void set_ui_shader(ShaderHandle s) { uiShader = s; }

        void set_ui_canvas(math::vec2 size) { uiCanvas = size; }

        void submit_ui_quad(const std::array<UiVertex, 4>& quad, const UiDrawState& state);
        void set_ui_behind_scene(bool behind) { uiBehindScene = behind; }

        TextureHandle white_texture() const { return whiteTexture; }

        TextureHandle black_texture() const { return blackTexture; }

        TextureHandle normal_texture() const { return normalTexture; }

        TextureHandle scene_color_texture() const { return sceneColorTexture; }
        TextureHandle scene_depth_texture() const { return sceneDepthTexture; }

        TextureHandle ui_backdrop_texture() const { return uiBackdropTexture; }

        TextureHandle default_texture(std::string_view sampler) const;
        bool has_global_texture(std::string_view sampler) const;

        u32 draw_call_count() const { return drawCalls.size(); }

        void set_culling(bool enabled) { cullEnabled = enabled; }

        bool culling() const { return cullEnabled; }

        void set_culling_frozen(bool frozen) { cullFrozen = frozen; }

        bool culling_frozen() const { return cullFrozen; }

        u32 culled_count() const { return culledLastFrame; }

        bool shadow_pass() const { return shadowPassActive; }

        Frustum cull_frustum() const;
        bool box_visible(const Frustum& frustum, const math::mat4& model, math::vec3 boundsMin,
                         math::vec3 boundsMax) const;

        void set_render_scale(float scale) { renderScale = scale; }

        float render_scale() const { return renderScale; }

    private:
        struct PoolRange
        {
            u32 first = 0, count = 0;
        };

        struct FormatPool
        {
            rhi::BufferId vbo, ibo;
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

        struct GpuBuffer
        {
            rhi::BufferId id;
            size_t size = 0;
            BufferUsage usage = BufferUsage::None;
        };

        enum class LayoutKind : u8
        {
            Mesh,
            Ui,
            Empty
        };

        struct PipelineKey
        {
            u32 shader = invalid_handle;
            LayoutKind layout = LayoutKind::Empty;
            VertexFormat format = VertexFormat::None;
            RenderState state{};
            bool depthTest = true;
            bool depthDone = false; // the depth is already there
            BlendFactor src = BlendFactor::SrcAlpha, dst = BlendFactor::InvSrcAlpha;
            BlendOp op = BlendOp::Add;
            std::array<PixelFormat, rhi::max_color_attachments> colors{};
            u8 colorCount = 0;
            PixelFormat depth = PixelFormat::None;
            float biasConstant = 0.0f, biasSlope = 0.0f;

            bool operator==(const PipelineKey& o) const;
        };

        struct PipelineKeyHash
        {
            size_t operator()(const PipelineKey& k) const;
        };

        struct PassFormats
        {
            std::array<PixelFormat, rhi::max_color_attachments> colors{};
            u8 colorCount = 0;
            PixelFormat depth = PixelFormat::None;
        };

        struct FrameData
        {
            rhi::TransientAlloc camera, scene, objects, joints;
            std::uint64_t sceneBytes = 0;
            std::uint64_t jointBytes = 0;
            u32 objectStride = 0;
        };

        struct UiBatch
        {
            UiDrawState state;
            u32 first = 0, count = 0;
        };

        struct VideoSlot
        {
            rhi::BufferId buffer;
            bool used = false;
        };

        class GpuTimerAdapter;
        class VideoReadback;

        static bool acquire_range(std::vector<PoolRange>& ranges, u32 count, u32& first);
        static void release_range(std::vector<PoolRange>& ranges, u32& end, u32 first, u32 count);

        TextureHandle store_texture(GpuTexture&& texture);
        bool builtin_texture(TextureHandle h) const;
        rhi::SamplerId sampler(const rhi::SamplerDesc& desc);
        TextureHandle make_texture(const rhi::TextureDesc& desc, const rhi::SamplerDesc& samplerDesc);
        void replace_texture(TextureHandle h, const rhi::TextureDesc& desc, const rhi::SamplerDesc& samplerDesc);
        ShaderLayout make_layout(const rhi::ShaderReflection& reflection, bool compute) const;
        class ShaderWatcher;
        bool build_shader(const shaderc::Program& program, bool compute, GpuShader& out, std::string* error);
        void install_shader(ShaderHandle h, GpuShader&& fresh);
        void install_compute_shader(ComputeShaderHandle h, GpuShader&& fresh);
        void destroy_pipelines(ShaderHandle h);
        rhi::PipelineId pipeline(const PipelineKey& key);
        rhi::GraphicsPipelineDesc pipeline_desc(const PipelineKey& key) const;
        void prepare_pipelines(std::span<const DrawCall> draws, RenderTargetHandle mainTarget);
        PipelineKey key_for(ShaderHandle shader, LayoutKind layout, VertexFormat fmt, const RenderState& state,
                            bool depthTest) const;
        void begin_pass(RenderTargetHandle target, rhi::LoadOp load);
        void end_pass();
        void bind_frame(const ShaderLayout& layout, const FrameData& fd);
        void bind_named_texture(const ShaderLayout& layout, std::string_view name, TextureHandle t);
        void bind_texture_index(const ShaderLayout& layout, u32 index, TextureHandle t, rhi::SamplerId override);
        void bind_named_samplers(const ShaderLayout& layout);
        rhi::SamplerId named_sampler(const std::string& name);
        void bind_params(const ShaderLayout& layout, std::span<const byte> params);
        void ensure_backbuffer(int w, int h, bool resizeDevice = true);
        void capture_video();

        std::unique_ptr<rhi::Device> device;
        Window& window;
        std::unique_ptr<GpuTimerAdapter> gpuTimer;
        std::unique_ptr<VideoReadback> videoReadback;
        std::unique_ptr<ShaderWatcher> shaderWatcher;
        std::vector<ShaderError> shaderErrors;

        int offscreenDepth = 0;

        std::vector<TextureHandle> freeTextures;
        std::vector<RenderTargetHandle> freeTargets;
        std::vector<BufferHandle> freeBuffers;
        std::vector<MaterialHandle> freeMaterials;
        std::vector<MeshHandle> freeMeshes;

        std::vector<UiVertex> uiVertices;
        std::vector<UiBatch> uiBatches;
        bool uiBehindScene = false;
        ShaderHandle uiShader = invalid_handle;
        math::vec2 uiCanvas{1280, 720};
        PresentView presentView;
        void present_transformed(rhi::TextureRegion src, rhi::TextureRegion dst);
        void render_ui(const FrameData& fd);

        void run_dispatches();

        std::string pendingScreenshot;
        std::string pendingEditorScreenshot;
        std::future<void> screenshotWrite;
        int captureW = 0, captureH = 0;

        std::vector<GpuBuffer> buffers;
        std::vector<GpuShader> compute_shaders;
        std::vector<ComputeDispatch> dispatches;

        DispatchSize maxGroups{};

        std::vector<byte> sceneUniforms;
        SceneUniformPatch sceneUniformPatch;
        bool shadowPassActive = false;
        MaterialHandle shadowMaterial = invalid_handle;
        ShaderHandle depthFirstShader = invalid_handle;

        struct SmallerShader
        {
            ShaderHandle full, smaller;
            std::vector<std::pair<std::string, int>> when;
            bool onlyShadows = false;
            std::vector<std::pair<u32, int>> checks; // offsets into the param block
            std::vector<u32> textures;               // where each of its textures is in the full shader
            bool usable = false;
        };

        std::vector<SmallerShader> smallerShaders;
        void match_smaller_shaders();
        const SmallerShader* smaller_shader(const Material& m) const;

        TextureHandle sceneColorTexture = 0;
        TextureHandle sceneDepthTexture = 0;
        int sceneDepthW = 0, sceneDepthH = 0;
        PixelFormat sceneDepthFormat = PixelFormat::None;
        int sceneColorW = 0, sceneColorH = 0;
        PostSettings post_{};
        std::vector<PostDraw> postDraws;
        std::vector<RadialBlur> radialBlurs;
        std::vector<RenderTargetHandle> radialTargets;
        RenderTargetHandle postOverlay = invalid_handle;
        RenderTargetHandle lateTarget = invalid_handle;
        ShaderHandle postBright = invalid_handle;
        ShaderHandle postBlur = invalid_handle;
        ShaderHandle postComposite = invalid_handle;
        ShaderHandle postBloomBlur = invalid_handle;
        ShaderHandle postBloomMix = invalid_handle;
        ShaderHandle postStarMask = invalid_handle;
        ShaderHandle postStarSmooth = invalid_handle;
        ShaderHandle postStarBlur = invalid_handle;
        ShaderHandle postLum = invalid_handle;
        ShaderHandle postAdapt = invalid_handle;
        ShaderHandle postDof = invalid_handle;
        ShaderHandle postDofHalf = invalid_handle;
        ShaderHandle postRadialBlur = invalid_handle;
        ShaderHandle postRadialDisc = invalid_handle;
        RenderTargetHandle lum64 = invalid_handle, lum16 = invalid_handle, lum4 = invalid_handle, lum1 = invalid_handle;
        RenderTargetHandle expA = invalid_handle, expB = invalid_handle;
        bool expFlip = false;
        bool expReset = true;
        std::chrono::steady_clock::time_point lastPostTime{};
        RenderTargetHandle hdrTarget = invalid_handle;
        struct BlurPair
        {
            RenderTargetHandle result = invalid_handle, scratch = invalid_handle;
        };
        RenderTargetHandle bloomMask = invalid_handle;
        std::array<BlurPair, 4> bloomLevels;
        std::vector<BlurPair> bloomStreakTargets;
        BloomStreaks bloomStreakKind = BloomStreaks::None;
        int bloomStreakCount = 0;
        BlurPair starTargets;
        int starHalvings = 0;
        std::vector<RenderTargetHandle> dofHalves;
        TextureHandle dofPicture = invalid_handle;
        RenderTargetHandle frameCapture = invalid_handle;
        int postW = 0, postH = 0;
        bool postActive = false;
        PixelFormat sceneColorFormat = PixelFormat::None;
        void ensure_post_targets(int w, int h);
        void ensure_late_target();
        RenderTargetHandle create_blur_target(int w, int h);
        void destroy_blur_pair(BlurPair& pair);
        void ensure_dof_halves();
        void destroy_dof_halves();
        void copy_captured_frame();
        void ensure_bloom_streaks();
        void ensure_star_targets(int halvings);
        RenderTargetHandle radial_target(float resolution);
        void prepare_radial_pipelines();
        void run_post(const FrameData& fd);
        void copy_scene_color(RenderTargetHandle source);
        void copy_scene_depth(RenderTargetHandle source);
        TextureHandle capture_ui_backdrop(const FrameData& fd);

        TextureHandle uiBackdropTexture = 0;
        RenderTargetHandle backdropA = invalid_handle, backdropB = invalid_handle;
        int backdropW = 0, backdropH = 0;

        RenderTargetHandle backbuffer = invalid_handle;
        RenderTargetHandle scaledCapture = invalid_handle;
        int backbufferW = 0, backbufferH = 0;
        int deviceW = 0, deviceH = 0;
        float renderScale = 1.0f;

        RenderTargetHandle passTarget = invalid_handle;
        bool passOpen = false;
        PassFormats passFormats;

        FormatPool& get_pool(VertexFormat fmt);

        void upload_materials();
        void cull_draw_calls();

        struct DataCheck;
        void remember_mesh(MeshHandle mesh, const MeshDescriptor& descriptor);
        void forget_mesh(MeshHandle mesh);
        void check_data(const FrameData& fd);
        void check_poses();
        void check_uploads(const FrameData& fd);
        void check_meshes();

        bool cullEnabled = true;
        bool cullFrozen = false;
        bool cullOffscreen = false;
        u32 cullPlaneCount = 6;
        float passBiasConstant = 0.0f, passBiasSlope = 0.0f;
        u32 culledLastFrame = 0;
        Frustum frozenFrustum{};

        RenderConfiguration cfg;
        std::unique_ptr<DataCheck> dataCheck;

        rhi::BufferId materialBuffer;
        u32 materialStride = 256;
        u32 materialCap = 0;
        std::vector<byte> materialStaging;

        std::vector<math::mat4> jointStaging;

        std::vector<DrawCall> drawCalls;
        std::vector<GpuMesh> meshes;
        std::vector<Material> materials;
        std::vector<GpuShader> shaders;
        struct ShaderBuild;
        std::unordered_map<u32, std::unique_ptr<ShaderBuild>> shaderBuilds;
        u32 nextShaderBuild = 1;
        std::vector<GpuTexture> textures;
        std::vector<GpuRenderTarget> targets;
        std::unordered_map<std::string, TextureHandle> globalTextures;
        StringMap<BufferHandle> globalStorage;
        RenderTargetHandle cubeRemapTarget = invalid_handle;
        RenderTargetHandle warmTarget = invalid_handle;
        RenderTargetHandle cubeCaptureTarget = invalid_handle;
        int cubeCaptureSize = 0;
        TextureHandle blackCube = 0;

        TextureHandle whiteTexture = 0, blackTexture = 0, normalTexture = 0;

        std::unordered_map<VertexFormat, FormatPool> pools;
        std::unordered_map<PipelineKey, rhi::PipelineId, PipelineKeyHash> pipelines;
        std::vector<std::pair<rhi::SamplerDesc, rhi::SamplerId>> samplers;

        CameraData camera_{};

        VideoRecorder video;
        std::array<VideoSlot, 3> videoSlots{};
        int videoW = 0, videoH = 0;
    };
}
