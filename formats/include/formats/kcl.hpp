#pragma once

#include "core/types.hpp"
#include "math/vector.hpp"

#include <memory>
#include <span>
#include <vector>

struct KclFile
{
    std::vector<math::vec3> positions;
    std::vector<u32> indices;
    std::vector<u16> attributes;
    math::vec3 min, max;
};

std::unique_ptr<KclFile> load_kcl(std::span<const byte> data);
