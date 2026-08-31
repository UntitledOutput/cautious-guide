#pragma once

#include "graphics/model_data.hpp"

#include <memory>

namespace graphics
{
    std::unique_ptr<ModelLoader> make_gltf_loader();
}
