#pragma once

#include "core/types.hpp"

#include <cstdint>
#include <functional>
#include <span>

namespace graphics
{
    struct SceneUniformContext
    {
        bool shadowPass = false;
        bool postEnabled = false;
    };

    using SceneUniformPatch = std::function<void(std::span<byte>, const SceneUniformContext&)>;

    constexpr std::uint64_t min_scene_uniform_bytes = 256;
}
