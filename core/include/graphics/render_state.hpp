#pragma once

#include "core/types.hpp"

#include <cstdint>

namespace graphics
{
    using MeshHandle = u32;
    using MaterialHandle = u32;
    using ShaderHandle = u32;
    using TextureHandle = u32;
    using ComputeShaderHandle = u32;
    using BufferHandle = u32;

    constexpr u32 invalid_handle = UINT32_MAX;

    enum class BlendMode : u8
    {
        Alpha,
        Additive,
        Subtract,
        Screen,
        Multiply
    };

    constexpr u8 all_shadow_layers = 0xff;

    struct RenderState
    {
        bool blend = false, depthWrite = true, cullBack = true;
        bool cullFront = false;
        bool wireframe = false;
        bool decal = false;
        bool sceneColor = false;
        bool sceneDepth = false;
        bool background = false;
        bool noDepthTest = false;
        bool additive = false;
        BlendMode blendMode = BlendMode::Alpha;
        u8 shadowLayers = all_shadow_layers;
        bool shadowOnly = false;
    };
}
