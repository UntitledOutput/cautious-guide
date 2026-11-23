#pragma once

#include "core/types.hpp"

#include <span>
#include <vector>

std::vector<byte> yaz0_decompress(std::span<const byte> src);
