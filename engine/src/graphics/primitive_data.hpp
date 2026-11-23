#pragma once

#include "core/types.hpp"
#include "graphics/primitive.hpp"

#include <span>

std::span<const byte> primitive_glb(PrimitiveType type);
