#pragma once

#include "core/types.hpp"
#include "graphics/pixel_format.hpp"
#include "graphics/render_types.hpp"
#include "math/vector.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace graphics::rhi
{
    template <class Tag>
    struct Id
    {
        u32 index = UINT32_MAX;
        u32 generation = 0;

        explicit operator bool() const { return index != UINT32_MAX; }

        bool operator==(const Id&) const = default;
    };

    using BufferId = Id<struct BufferTag>;
    using TextureId = Id<struct TextureTag>;
    using SamplerId = Id<struct SamplerTag>;
    using ShaderId = Id<struct ShaderTag>;
    using PipelineId = Id<struct PipelineTag>;
    using ComputePipelineId = Id<struct ComputePipelineTag>;

    enum class Backend : u8
    {
        Auto,
        OpenGL,
        Metal,
        Deko3d
    };

    constexpr const char* backend_name(Backend backend)
    {
        switch (backend)
        {
            case Backend::Metal:
                return "Metal";
            case Backend::Deko3d:
                return "deko3d";
            default:
                return "OpenGL";
        }
    }

    template <class E>
    constexpr E flags_or(E a, E b)
    {
        return E(u32(a) | u32(b));
    }

    template <class E>
    constexpr bool has_flag(E value, E flag)
    {
        return (u32(value) & u32(flag)) == u32(flag);
    }

    enum class BufferUsage : u32
    {
        None = 0,
        Vertex = 1 << 0,
        Index = 1 << 1,
        Uniform = 1 << 2,
        Storage = 1 << 3,
        Indirect = 1 << 4,
        TransferSrc = 1 << 5,
        TransferDst = 1 << 6
    };

    constexpr BufferUsage operator|(BufferUsage a, BufferUsage b) { return flags_or(a, b); }

    enum class MemoryHint : u8
    {
        GpuOnly,
        Upload,
        Readback
    };

    struct BufferDesc
    {
        std::uint64_t size = 0;
        BufferUsage usage = BufferUsage::None;
        MemoryHint memory = MemoryHint::GpuOnly;
        const char* label = nullptr;
    };

    enum class TextureType : u8
    {
        Tex2D,
        Cube,
        Tex2DArray
    };

    enum class TextureUsage : u32
    {
        None = 0,
        Sampled = 1 << 0,
        RenderTarget = 1 << 1,
        Storage = 1 << 2,
        TransferSrc = 1 << 3,
        TransferDst = 1 << 4
    };

    constexpr TextureUsage operator|(TextureUsage a, TextureUsage b) { return flags_or(a, b); }

    struct TextureDesc
    {
        TextureType type = TextureType::Tex2D;
        PixelFormat format = PixelFormat::RGBA8;
        u32 width = 1;
        u32 height = 1;
        u32 mipLevels = 1;
        u32 layers = 1;
        u32 swizzle = default_swizzle;
        TextureUsage usage = TextureUsage::Sampled | TextureUsage::TransferDst;
        const char* label = nullptr;
    };

    enum class Filter : u8
    {
        Nearest,
        Linear
    };

    enum class MipFilter : u8
    {
        None,
        Nearest,
        Linear
    };

    enum class Wrap : u8
    {
        Repeat,
        Clamp,
        Mirror
    };

    struct SamplerDesc
    {
        Filter min = Filter::Linear;
        Filter mag = Filter::Linear;
        MipFilter mip = MipFilter::None;
        Wrap u = Wrap::Repeat;
        Wrap v = Wrap::Repeat;
        Wrap w = Wrap::Repeat;

        bool operator==(const SamplerDesc&) const = default;
    };

    enum class ShaderStage : u8
    {
        Vertex = 1 << 0,
        Fragment = 1 << 1,
        Compute = 1 << 2
    };

    enum class ShaderCodeKind : u8
    {
        GlslSource,
        Glsl,
        Msl,
        SpirV,
        Dksh
    };

    struct ShaderStageCode
    {
        ShaderStage stage;
        std::string code;
        std::string entry = "main";
    };

    struct ShaderDesc
    {
        ShaderCodeKind kind = ShaderCodeKind::GlslSource;
        std::vector<ShaderStageCode> stages;
        const char* label = nullptr;
        bool preciseMath = false;
    };

    enum class ParamType : u8
    {
        Unknown,
        Float,
        Vec2,
        Vec3,
        Vec4,
        Int,
        IVec2,
        IVec3,
        IVec4,
        UInt,
        UVec2,
        UVec3,
        UVec4,
        Bool,
        Mat4
    };

    struct ShaderParam
    {
        std::string name;
        u32 offset = 0;
        u32 size = 0;
        ParamType type = ParamType::Unknown;
    };

    enum class BindingKind : u8
    {
        UniformBuffer,
        StorageBuffer,
        Texture,
        Sampler,
        StorageImage
    };

    struct ShaderBinding
    {
        std::string name;
        BindingKind kind = BindingKind::UniformBuffer;
        u32 slot = 0;
        u32 samplerSlot = UINT32_MAX;
        std::string sampler;
        bool combined = true;
        u32 size = 0;
        PixelFormat format = PixelFormat::None;
        TextureType textureType = TextureType::Tex2D;
        std::vector<ShaderParam> members;
    };

    struct ShaderReflection
    {
        std::vector<ShaderBinding> bindings;
        u32 localSize[3] = {1, 1, 1};
    };

    enum class VertexAttribFormat : u8
    {
        Float2,
        Float3,
        Float4,
        UShort4,
        UByte4Norm
    };

    struct VertexAttribute
    {
        u8 location = 0;
        VertexAttribFormat format = VertexAttribFormat::Float4;
        u32 offset = 0;

        bool operator==(const VertexAttribute&) const = default;
    };

    struct VertexLayout
    {
        u32 stride = 0;
        std::vector<VertexAttribute> attributes;

        bool operator==(const VertexLayout&) const = default;
    };

    enum class CullMode : u8
    {
        None,
        Back,
        Front
    };

    enum class CompareOp : u8
    {
        Never,
        Less,
        LessEqual,
        Equal,
        Greater,
        Always
    };

    struct BlendState
    {
        bool enabled = false;
        BlendFactor src = BlendFactor::SrcAlpha;
        BlendFactor dst = BlendFactor::InvSrcAlpha;
        BlendOp op = BlendOp::Add;

        bool operator==(const BlendState&) const = default;
    };

    struct RasterState
    {
        CullMode cull = CullMode::Back;
        bool wireframe = false;
        bool depthBias = false;
        float depthBiasConstant = 0.0f;
        float depthBiasSlope = 0.0f;

        bool operator==(const RasterState&) const = default;
    };

    struct DepthState
    {
        bool test = true;
        bool write = true;
        CompareOp compare = CompareOp::Less;

        bool operator==(const DepthState&) const = default;
    };

    constexpr u32 max_color_attachments = 8;

    struct GraphicsPipelineDesc
    {
        ShaderId shader;
        VertexLayout vertex;
        RasterState raster;
        DepthState depth;
        BlendState blend;
        std::array<PixelFormat, max_color_attachments> colorFormats{};
        u8 colorCount = 0;
        PixelFormat depthFormat = PixelFormat::None;
        const char* label = nullptr;
    };

    struct ComputePipelineDesc
    {
        ShaderId shader;
        const char* label = nullptr;
    };

    enum class LoadOp : u8
    {
        Load,
        Clear,
        DontCare
    };

    enum class StoreOp : u8
    {
        Store,
        DontCare
    };

    struct ColorAttachment
    {
        TextureId texture;
        u32 mip = 0;
        u32 slice = 0;
        LoadOp load = LoadOp::Clear;
        StoreOp store = StoreOp::Store;
        math::vec4 clear{0, 0, 0, 0};
    };

    struct DepthAttachment
    {
        TextureId texture;
        LoadOp load = LoadOp::Clear;
        StoreOp store = StoreOp::Store;
        float clear = 1.0f;
    };

    struct RenderPassDesc
    {
        std::array<ColorAttachment, max_color_attachments> colors{};
        u8 colorCount = 0;
        DepthAttachment depth;
        const char* label = nullptr;
    };

    enum class Barrier : u32
    {
        None = 0,
        StorageBuffer = 1 << 0,
        StorageImage = 1 << 1,
        Uniform = 1 << 2,
        Vertex = 1 << 3,
        Index = 1 << 4,
        Indirect = 1 << 5,
        Sampled = 1 << 6,
        RenderTarget = 1 << 7,
        Transfer = 1 << 8,
        Host = 1 << 9,
        All = 0xFFFFFFFFu
    };

    constexpr Barrier operator|(Barrier a, Barrier b) { return flags_or(a, b); }

    enum class IndexType : u8
    {
        U16,
        U32
    };

    struct TextureRegion
    {
        TextureId texture;
        u32 mip = 0;
        u32 slice = 0;
        u32 x = 0;
        u32 y = 0;
        u32 width = 0;
        u32 height = 0;
    };

    struct TransientAlloc
    {
        BufferId buffer;
        std::uint64_t offset = 0;
        void* cpu = nullptr;
    };

    struct DeviceCaps
    {
        std::string name;
        std::string backendName;
        u32 uniformAlignment = 256;
        u32 storageAlignment = 256;
        u32 maxComputeGroups[3] = {65535, 65535, 65535};
        u32 maxThreadsPerGroup = 1024;
        u32 maxStorageBuffers = 16;
        u32 maxSamplersPerStage = 16;
        bool unifiedMemory = false;
        bool timestamps = false;
    };
}
