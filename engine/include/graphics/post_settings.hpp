#pragma once

#include "math/vector.hpp"

namespace graphics
{
    struct PostSettings
    {
        bool enabled = false;
        bool bloom = true;
        float bloomThreshold = 1.0f;
        float bloomIntensity = 0.5f;
        int bloomIterations = 5;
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
        math::vec4 bloomBalance{1.0f, 1.0f, 1.0f, 1.0f};
        float bloomLuminance = 1.0f;
        float bloomExpand = 1.0f;
    };
}