#pragma once

#include "math/vector.hpp"

#include <array>

namespace graphics
{
    enum class BloomStreaks
    {
        None,
        Sideways,
        Upright
    };

    struct DistanceRamp
    {
        float start = 0.0f;
        float end = 1.0f;
        float from = 1.0f;
        float to = 1.0f;
    };

    struct BloomSettings
    {
        bool enabled = false;
        float threshold = 1.0f;
        float range = 1.0f;
        float intensity = 0.5f;
        math::vec4 balance{1.0f, 1.0f, 1.0f, 1.0f};
        DistanceRamp distance{.from = 0.0f, .to = 0.0f};
        std::array<math::vec3, 4> colors{math::vec3{0.5f, 0.5f, 0.5f}, math::vec3{0.5f, 0.5f, 0.5f},
                                         math::vec3{0.5f, 0.5f, 0.5f}, math::vec3{0.5f, 0.5f, 0.5f}};
        math::vec3 gather{1.0f, 1.0f, 1.0f};
        BloomStreaks streaks = BloomStreaks::None;
        int streakRounds = 3;
        float streakIntensity = 1.0f;
        math::vec3 streakColor{1.0f, 1.0f, 1.0f};
        DistanceRamp streakDistance;
    };

    struct StarSettings
    {
        bool enabled = false;
        float threshold = 1.0f;
        float intensity = 1.0f;
        float spread = 1.6f;
        math::vec2 angles{45.0f, 45.0f};
        int passes = 3;
        int maskSmooths = 1;
        int smooths = 1;
        int halvings = 3;
    };

    struct PostSettings
    {
        bool enabled = false;
        BloomSettings bloom;
        StarSettings stars;
        bool dof = false;
        float dofStart = 250.0f;
        float dofEnd = 5000.0f;
        float dofLevel = 1.5f;
        bool vignette = false;
        math::vec4 vignetteColor{0.0f, 0.0f, 0.0f, 1.0f};
        math::vec2 vignetteRange{0.4f, 0.75f};
        math::vec2 vignetteScale{1.0f, 1.0f};
        math::vec2 vignetteOffset{0.0f, 0.0f};
        float vignetteBlur = 0.0f;
        bool autoExposure = true;
        float exposure = 1.0f;
        float exposureMin = 0.25f;
        float exposureMax = 5.0f;
        float exposureMid = 0.3f;
        float exposureMidRef = 0.3f;
        float exposureBlendUp = 0.15f;
        float exposureBlendDown = 0.025f;
        math::vec2 exposureMeterOffset{0.0f, 0.0f};
        math::vec2 exposureMeterScale{1.0f, 1.0f};
    };
}