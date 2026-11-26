#pragma once

#include "graphics/model.hpp"

#include <vector>

struct ModelRenderer
{
    graphics::ModelHandle model = graphics::invalid_model;
    std::vector<graphics::MaterialHandle> overrides;
    bool visible = true;
    bool castShadow = true;
    bool ownsOverrides = false;
};
