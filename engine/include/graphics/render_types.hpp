#pragma once

#include "core/types.hpp"
#include "graphics/render_target.hpp"
#include "graphics/vertex.hpp"
#include "math/matrix.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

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

        RenderTargetHandle target = invalid_handle;

        bool castShadow = true;
        bool cull = true;
    };
}
