#pragma once
#include "core/util.hpp"
#include "unordered_map"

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
        std::unordered_map<std::string, ShaderParamInfo> params; // name -> parameter
        std::unordered_map<std::string, u32> samplers; // name -> texture unit
        std::unordered_map<std::string, u32> images; // name -> image unit
        std::unordered_map<std::string, u32> storageBlocks; // name -> block index
        u32 blockSize = 0;
        u32 localSize[3] = {1, 1, 1}; // compute shaders only
    };

    class GpuShader
    {
        class_def_no_destructor(GpuShader, u32 handle)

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
        u32 gpuOffset; // offset in the material buffer;
        bool dirty = true;
    };
}
