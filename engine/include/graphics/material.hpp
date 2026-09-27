#pragma once
#include "core/types.hpp"
#include "graphics/render_state.hpp"
#include "graphics/rhi/rhi_types.hpp"

#include <cstring>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace graphics
{
    class RenderMgr;

    struct StringHash
    {
        using is_transparent = void;
        size_t operator()(std::string_view s) const noexcept { return std::hash<std::string_view>{}(s); }
    };

    template <typename T>
    using StringMap = std::unordered_map<std::string, T, StringHash, std::equal_to<>>;

    struct ShaderParamInfo
    {
        u32 offset;
        u32 size;
        u32 type;
    };

    constexpr u32 no_slot = UINT32_MAX;

    struct TextureBinding
    {
        u32 texture = 0;
        u32 slot = 0;
        u32 samplerSlot = no_slot;
        std::string sampler;
    };

    struct ShaderLayout
    {
        StringMap<ShaderParamInfo> params;
        StringMap<u32> samplers;
        StringMap<u32> images;
        StringMap<u32> storageBlocks;
        std::vector<TextureBinding> textureBindings;
        std::vector<std::pair<std::string, u32>> samplerBindings;
        u32 blockSize = 0;
        u32 localSize[3] = {1, 1, 1};
        u32 paramSlot = no_slot;
        u32 cameraSlot = no_slot;
        u32 objectSlot = no_slot;
        u32 sceneSlot = no_slot;
        u32 jointSlot = no_slot;
        u32 instanceSlot = no_slot;
    };

    class GpuShader
    {
    public:
        GpuShader() = default;
        ~GpuShader() = default;
        GpuShader(const GpuShader&) = delete;
        GpuShader& operator=(const GpuShader&) = delete;

        GpuShader(GpuShader&& o) noexcept = default;
        GpuShader& operator=(GpuShader&& o) noexcept = default;

        ShaderLayout layout;

    private:
        friend RenderMgr;
        rhi::ShaderId id;
        rhi::ComputePipelineId compute;
        std::string program;
    };

    struct Material
    {
        u32 shader;
        RenderState state;
        std::vector<byte> params;
        std::vector<u32> textures;
        u32 gpuOffset;
        u32 storage = no_slot;
        bool dirty = true;
        bool alive = true;
        bool visible = true;
    };
}
