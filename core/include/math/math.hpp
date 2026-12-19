#pragma once
#include "math/matrix.hpp"
#include "math/quaternion.hpp"
#include "math/vector.hpp"
#include "core/types.hpp"
#include <bit>
#include <random>

namespace math
{
    inline float lerp(float a, float b, float t) { return a + (b - a) * t; }

    inline float abs(float v) { return v < 0.0f ? -v : v; }

    inline float clamp(float v, float min, float max) { return v < min ? min : (v > max ? max : v); }

    inline float random(float min, float max) {
        thread_local std::mt19937 engine{ std::random_device{}() };
        std::uniform_real_distribution<float> dist(min, max);
        return dist(engine);
    }

    inline u16 float_to_half(float v)
    {
        const u32 x = std::bit_cast<u32>(v);
        const u32 sign = (x >> 16) & 0x8000;
        const int exponent = int((x >> 23) & 0xFF) - 127 + 15;
        const u32 mantissa = (x >> 13) & 0x3FF;
        if (exponent <= 0)
            return u16(sign);
        if (exponent >= 31)
            return u16(sign | 0x7BFF);
        return u16(sign | (u32(exponent) << 10) | mantissa);
    }
}
