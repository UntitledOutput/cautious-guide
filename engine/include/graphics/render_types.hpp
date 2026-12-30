#pragma once

#include "io/byte_blob.hpp"
#include "core/types.hpp"
#include "graphics/pixel_format.hpp"
#include "graphics/render_state.hpp"
#include "graphics/render_target.hpp"
#include "graphics/vertex.hpp"
#include "math/matrix.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace graphics
{
    struct MeshData;

    enum class BufferUsage : u32
    {
        None = 0,
        Storage = 1 << 0,
        Vertex = 1 << 1,
        Index = 1 << 2,
        Indirect = 1 << 3,
        Readback = 1 << 4
    };

    constexpr BufferUsage operator|(BufferUsage a, BufferUsage b) { return BufferUsage(u32(a) | u32(b)); };

    constexpr BufferUsage operator&(BufferUsage a, BufferUsage b) { return BufferUsage(u32(a) & u32(b)); };

    enum class Access : u32
    {
        Read = 0,
        Write = 1,
        ReadWrite = 2
    };

    struct BufferDescriptor
    {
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
        std::string program;
        std::string directory;
    };

    struct ComputeShaderDescriptor
    {
        std::string program;
    };

    struct TextureDescriptor
    {
        int width;
        int height;
        std::span<const byte> data;
        PixelFormat format;
        bool sRGB;

        bool generate_mips = true;
        bool has_data = true;

        bool is_storage = false;
        std::span<const filesys::ByteBlob> levels{};
        u32 swizzle = default_swizzle;
        bool clampU = false, clampV = false;
    };

    struct DispatchSize
    {
        u32 x = 1, y = 1, z = 1;
    };

    struct ComputeBinding
    {
        enum class Kind : u32
        {
            Buffer,
            Image
        } kind;
        u32 slot;
        u32 resource;
        Access access;
    };

    struct ComputeDispatch
    {
        ComputeShaderHandle shader = invalid_handle;
        DispatchSize groups;
        std::vector<ComputeBinding> bindings;
        std::vector<byte> params;
    };

    struct Frustum
    {
        math::vec4 planes[6];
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
        i32 order = 0;

        RenderTargetHandle target = invalid_handle;

        bool late = false; // over the finished picture and under the ui
        bool castShadow = true;
        bool cull = true;
        u8 shadowLayers = all_shadow_layers;
    };

    struct ShadowPassOptions
    {
        u8 layers = all_shadow_layers;
        float biasConstant = 0.0f;
        float biasSlope = 0.0f;
    };

    enum class UiWrap : u8
    {
        Clamp,
        Repeat,
        Mirror
    };

    enum class BlendFactor : u8
    {
        Zero,
        One,
        DstColor,
        InvDstColor,
        SrcAlpha,
        InvSrcAlpha,
        DstAlpha,
        InvDstAlpha,
        SrcColor,
        InvSrcColor
    };

    enum class BlendOp : u8
    {
        Add,
        Subtract,
        ReverseSubtract,
        Min,
        Max
    };

    enum class UiShade : u8
    {
        Texture,
        OutlinedGlyph
    };

    enum class UiCombine : u8
    {
        Replace,
        Modulate,
        Add,
        Exclusion,
        Interpolate,
        Subtract,
        Dodge,
        Burn,
        Overlay,
        Indirect,
        BlendIndirect,
        EachIndirect,
        Keep
    };

    enum class UiAlphaCombine : u8
    {
        Max,
        Min,
        Keep
    };

    constexpr int ui_max_textures = 3;

    struct UiVertex
    {
        math::vec2 position;
        math::vec2 uv[ui_max_textures];
        math::vec4 color;
    };

    struct PresentView
    {
        math::vec2 offset{0, 0};
        float scale = 1.0f;
        math::vec4 background{0.06f, 0.06f, 0.07f, 1.0f};

        bool identity() const { return scale == 1.0f && offset.x == 0.0f && offset.y == 0.0f; }
    };

    struct UiDrawState
    {
        std::array<TextureHandle, ui_max_textures> textures{invalid_handle, invalid_handle, invalid_handle};
        std::array<UiWrap, ui_max_textures> wrapS{UiWrap::Clamp, UiWrap::Clamp, UiWrap::Clamp};
        std::array<UiWrap, ui_max_textures> wrapT{UiWrap::Clamp, UiWrap::Clamp, UiWrap::Clamp};
        std::array<UiCombine, ui_max_textures - 1> colorCombine{UiCombine::Keep, UiCombine::Keep};
        std::array<UiAlphaCombine, ui_max_textures - 1> alphaCombine{UiAlphaCombine::Keep, UiAlphaCombine::Keep};
        u8 textureCount = 0;
        math::vec4 black{0, 0, 0, 0};
        math::vec4 white{1, 1, 1, 1};
        BlendOp op = BlendOp::Add;
        BlendFactor src = BlendFactor::SrcAlpha, dst = BlendFactor::InvSrcAlpha;
        UiShade shade = UiShade::Texture;
        bool clipped = false;
        math::vec4 clip{0, 0, 0, 0};
        u8 alphaFunc = 7;
        float alphaRef = 0.0f;
        math::vec4 indirect{0, 0, 1, 0};
        bool behindScene = false;
        bool operator==(const UiDrawState&) const = default;
    };
}
