#pragma once
#include "core/types.hpp"
#include "unordered_map"

#include <string>
#include <unordered_map>
#include <vector>

namespace graphics
{
    class RenderMgr;

    struct ShaderParamInfo
    {
        u32 offset;
        u32 size;
        u32 type;
    };

    struct ShaderLayout
    {
        std::unordered_map<std::string, ShaderParamInfo> params;
        std::unordered_map<std::string, u32> samplers;
        std::unordered_map<std::string, u32> images;
        std::unordered_map<std::string, u32> storageBlocks;
        u32 blockSize = 0;
        u32 localSize[3] = {1, 1, 1};
    };

    class GpuShader
    {
    public:
        explicit GpuShader(u32 handle);
        ~GpuShader();
        GpuShader(const GpuShader&) = delete;
        GpuShader& operator=(const GpuShader&) = delete;

        GpuShader(GpuShader&& o) noexcept;
        GpuShader& operator=(GpuShader&& o) noexcept;

        ShaderLayout layout;

    private:
        friend RenderMgr;
        u32 handle;
    };

    struct RenderState
    {
        bool blend = false, depthWrite = true, cullBack = true;
        bool wireframe = false;
        bool decal = false;
        bool sceneColor = false;
        bool background = false;
    };

    struct Material
    {
        u32 shader;
        RenderState state;
        std::vector<byte> params;
        std::vector<u32> textures;
        u32 gpuOffset;
        bool dirty = true;
        bool alive = true;
    };
}
