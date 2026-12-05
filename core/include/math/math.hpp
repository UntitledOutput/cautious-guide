#pragma once
#include "math/matrix.hpp"
#include "math/quaternion.hpp"
#include "math/vector.hpp"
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
}
