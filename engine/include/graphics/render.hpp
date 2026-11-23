#pragma once

#include "vertex.hpp"
#include "material.hpp"
#include <vector>
#include <unordered_map>
#include <span>
#include <cstring>

#include "camera.hpp"
#include "texture.hpp"
#include "render_target.hpp"
#include "video_recorder.hpp"

namespace graphics
{
    struct MeshData;


    using MeshHandle = u32;
    using MaterialHandle = u32;
    using ShaderHandle = u32;
    using TextureHandle = u32;
    using ComputeShaderHandle = u32;
    using BufferHandle = u32;

    constexpr u32 invalid_handle = UINT32_MAX;

    enum class BufferUsage : u32 {
        None = 0,
        Storage = 1 << 0,
        Vertex = 1 << 1,
        Index = 1 << 2,
        Indirect = 1 << 3,
        Readback = 1 << 4
    };
    constexpr BufferUsage operator|(BufferUsage a, BufferUsage b) { return BufferUsage(u32(a) | u32(b)); };
    constexpr BufferUsage operator&(BufferUsage a, BufferUsage b) { return BufferUsage(u32(a) & u32(b)); };

    enum class Access : u32 {
        Read = 0,
        Write = 1,
        ReadWrite = 2
    };

    struct BufferDescriptor {
        size_t size;
        BufferUsage usage;

        std::span<const byte> initialData;
    };

    struct MeshDescriptor
    {
        VertexFormat format;
        std::span<const Vertex> vertices;
        std::span<const u32> indices;
    };

    struct ShaderDescriptor
    {
        std::string vertexSource;
        std::string fragmentSource;
    };

    struct ComputeShaderDescriptor
    {
        std::string computeSource;
    };

    struct TextureDescriptor
    {
        int width;
        int height;
        std::span<const byte> data;
        u32 format;
        bool sRGB;

        bool generate_mips = true;
        bool has_data = true;

        bool is_storage = false;
        u32 internalFormat = 0;
    };


    struct DispatchSize {
        u32 x = 1, y = 1, z = 1;
    };

    struct ComputeBinding {
        enum class Kind : u32 { Buffer, Image } kind;
        u32 slot;
        u32 resource;
        Access access;
    };

    struct ComputeDispatch {
        ComputeShaderHandle shader = invalid_handle;
        DispatchSize groups;
        std::vector<ComputeBinding> bindings;
        std::vector<byte> params;
    };


    struct DrawCall
    {
        u32 mesh;
        u32 material;
        math::mat4 model;
        u32 jointOffset = 0;
        u32 jointCount = 0;

        u32 instanceCount = 1;
        BufferHandle instanceBuffer = invalid_handle;

        RenderTargetHandle target = invalid_handle; 

        bool castShadow = true;
    };

    struct SceneLighting
    {
        math::vec4 sunDirection{0.4f, 1.0f, 0.3f, 0.0f};
        math::vec4 sunColor{2.0f, 1.94f, 1.8f, 0.0f};
        math::vec4 skyColor{0.42f, 0.52f, 0.68f, 0.0f};
        math::vec4 groundColor{0.28f, 0.26f, 0.24f, 0.0f};
        math::vec4 fogColor{0.62f, 0.7f, 1.0f, 0.6f};
        math::vec4 fogParams{300.0f, 2500.0f, 0.0f, 0.0f};
        math::mat4 shadowViewProj = math::mat4::identity();
        math::vec4 shadowParams{0.0f, 0.0f, 0.0f, 0.0f};
        math::vec4 fog2Color{1.0f, 1.0f, 1.0f, 0.0f};
        math::vec4 fog2Params{0.0f, 0.0f, 0.0f, 0.0f};
        math::vec4 cloudParams{0.0f, 0.0f, 0.0f, 0.0f};
        math::vec4 cloudScroll{0.0f, 0.0f, 1.0f, 1.0f};
        math::vec4 blobShadow{0.0f, 0.0f, 0.0f, 0.0f};
        math::vec4 blobParams{0.0f, 0.0f, 0.0f, 0.0f};
        math::vec4 ccParams{1.0f, 1.0f, 1.0f, 0.0f};
        math::vec4 ccTint{1.0f, 1.0f, 1.0f, 1.0f};
        math::vec4 postParams{0.0f, 0.0f, 1.0f, 0.0f};
        math::vec4 paintHighlightDir[5]{};
        math::vec4 paintHighlightColor[5]{};
        math::vec4 actorSkyColor{1.0f, 1.0f, 1.0f, 1.0f};
        math::vec4 actorGroundColor{0.0f, 0.0f, 0.0f, 1.0f};
        math::vec4 actorHemiDir{0.0f, 1.0f, 0.0f, 1.0f};
        math::vec4 debugParams{0.0f, 0.0f, 0.0f, 0.0f};
    };

    struct PostSettings
    {
        bool enabled = false;
        bool bloom = true;
        float bloomThreshold = 1.0f;
        float bloomIntensity = 0.5f;
        int bloomIterations = 5;
        bool dof = false;
        float dofStart = 250.0f;
        float dofEnd = 5000.0f;
        float dofLevel = 1.5f;
        bool autoExposure = true;
        float exposure = 1.0f;
        float exposureRefLuminance = 0.0876f;
        float exposureRefValue = 1.38f;
        float exposureStrength = 0.75f;
        float exposureMin = 0.4f;
        float exposureMax = 2.5f;
        float exposureSpeed = 1.5f;
    };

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
        
        template<typename T>
        void set_material_param(MaterialHandle h, std::string_view name, const T& value)
        {
            Material& m = materials[h];
            const auto& params = shaders[m.shader].layout.params;
            auto it = params.find(std::string(name));
            if (it == params.end())
                return; 
            if (sizeof(T) > it->second.size)
                throw_error("param type doesn't match the shader");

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

        void set_material_render_params(MaterialHandle h, RenderState state) { Material& m = materials[h];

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

        u32 push_joints(std::span<const math::mat4> joints);

        ShaderHandle create_shader(const ShaderDescriptor& descriptor);
        MaterialHandle create_material(const ShaderHandle& shader);
        MaterialHandle clone_material(MaterialHandle src);
        MeshHandle create_mesh(const MeshDescriptor& descriptor);
        TextureHandle create_texture(const TextureDescriptor& descriptor);
        TextureHandle create_cubemap(int size);
        void capture_cubemap(TextureHandle cube, math::vec3 position, float zNear, float zFar,
                             const std::function<void()>& submit);
        void set_global_texture(std::string_view sampler, TextureHandle texture);

        u32 texture_count() const { return u32(textures.size()); }
        u32 native_texture(TextureHandle h) const
        {
            constexpr u32 gl_texture_2d = 0x0DE1;
            return h < textures.size() && textures[h].target == gl_texture_2d ? textures[h].handle : 0;
        }

        void render_shadow_map(RenderTargetHandle target, const CameraData& lightView,
                               const std::function<void()>& submit);
        RenderTargetHandle create_render_target(const RenderTargetDescriptor& descriptor);
        TextureHandle render_target_texture(RenderTargetHandle h, u32 attachment = 0) ret(targets[h].colors[attachment])
        TextureHandle render_target_depth(RenderTargetHandle h) ret(targets[h].depth)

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

        template<typename T>
        void set_dispatch_param(ComputeDispatch& d, std::string_view name, const T& value)
        {
            const auto& params = compute_shaders[d.shader].layout.params;
            auto it = params.find(std::string(name));
            if (it == params.end())
                return; 
            if (sizeof(T) > it->second.size)
                throw_error("param type doesn't match the shader");
            std::memcpy(d.params.data() + it->second.offset, &value, sizeof(T));
        }

        void set_scene_lighting(const SceneLighting& l) { lighting_ = l; }
        const SceneLighting& scene_lighting() const { return lighting_; }

        void submit_draw_call(const DrawCall& drawCall);

        void screenshot(std::string filename);
        void request_screenshot(std::string filename) { pendingScreenshot = std::move(filename); }

        void flush(); 
        
        // recompiles in place; materials keep their values. on failure the old program stays and error gets the log
        bool reload_shader(ShaderHandle h, const ShaderDescriptor& descriptor, std::string* error = nullptr);
        bool reload_compute_shader(ComputeShaderHandle h, const ComputeShaderDescriptor& descriptor,
                                   std::string* error = nullptr);

        TextureHandle white_texture() ret(whiteTexture);
        TextureHandle black_texture() ret(blackTexture);
        TextureHandle normal_texture() ret(normalTexture);
        TextureHandle scene_color_texture() ret(sceneColorTexture);

        TextureHandle default_texture(std::string_view sampler) const;

        u32 draw_call_count() ret(drawCalls.size())

    private:
        struct FormatPool
        {
            uint vao = 0, vbo = 0, ibo = 0;
            u32 vertexCt = 0, indexCt = 0;
            u32 vertexCap = 0, indexCap = 0;
        };

        struct GpuMesh
        {
            VertexFormat fmt;
            u32 base_vtx, first_idx, idx;
        };

        struct GpuBuffer
        {
            uint handle = 0;
            size_t size = 0;
            BufferUsage usage = BufferUsage::None;
        };

        void run_dispatches();

                std::string pendingScreenshot;

        std::vector<GpuBuffer> buffers;
        std::vector<GpuShader> compute_shaders;
        std::vector<ComputeDispatch> dispatches;

        uint computeParamsBuffer = 0;
        u32 computeParamsCap = 0;
        std::vector<byte> computeParamsStaging;
        DispatchSize maxGroups{};

        SceneLighting lighting_{};
        uint sceneBuffer = 0;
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
        uint postVao = 0;
        RenderTargetHandle hdrTarget = invalid_handle;
        RenderTargetHandle bloomA = invalid_handle, bloomB = invalid_handle;
        RenderTargetHandle dofA = invalid_handle, dofB = invalid_handle;
        int postW = 0, postH = 0;
        bool postActive = false;
        uint sceneColorFormat = 0;
        void ensure_post_targets(int w, int h);
        void bind_main_target(const int* vp);
        void run_post(const int* vp);
        void copy_scene_color(int x, int y, int w, int h, uint internalFormat);

        FormatPool& get_pool(VertexFormat fmt);

        void upload_materials();

        RenderConfiguration cfg;

        uint materialBuffer = 0;
        u32 materialStride = 256;
        u32 materialCap = 0;

        uint jointBuffer = 0;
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
        uint cameraBuffer = 0;
        uint objectBuffer = 0;
        u32 objectCap = 0;
        std::vector<byte> objectStaging;

        VideoRecorder video;
    };

} 
