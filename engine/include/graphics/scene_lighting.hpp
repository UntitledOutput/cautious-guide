#pragma once

#include "math/matrix.hpp"
#include "math/vector.hpp"

namespace graphics
{
    struct SceneLighting
    {
        math::vec4 sunDirection{0.4f, 1.0f, 0.3f, 0.0f};
        math::vec4 sunColor{2.0f, 1.94f, 1.8f, 0.0f};
        math::vec4 skyColor{0.42f, 0.52f, 0.68f, 0.0f};
        math::vec4 groundColor{0.28f, 0.26f, 0.24f, 0.0f};
        math::vec4 fogColor{0.62f, 0.7f, 1.0f, 0.6f};
        math::vec4 fogParams{300.0f, 2500.0f, 0.0f, 0.0f};
        math::mat4 shadowViewProj = math::mat4::identity();
        math::vec4 shadowParams{0.0f, 0.0f, 0.0f, 0.0f};
        math::vec4 fog2Color{1.0f, 1.0f, 1.0f, 0.0f};
        math::vec4 fog2Params{0.0f, 0.0f, 0.0f, 0.0f};
        math::vec4 cloudParams{0.0f, 0.0f, 0.0f, 0.0f};
        math::vec4 cloudScroll{0.0f, 0.0f, 1.0f, 1.0f};
        math::vec4 blobShadow{0.0f, 0.0f, 0.0f, 0.0f};
        math::vec4 blobParams{0.0f, 0.0f, 0.0f, 0.0f};
        math::vec4 ccParams{1.0f, 1.0f, 1.0f, 0.0f};
        math::vec4 ccTint{1.0f, 1.0f, 1.0f, 1.0f};
        math::vec4 postParams{0.0f, 0.0f, 1.0f, 0.0f};
        math::vec4 paintHighlightDir[5]{};
        math::vec4 paintHighlightColor[5]{};
        math::vec4 actorSkyColor{1.0f, 1.0f, 1.0f, 1.0f};
        math::vec4 actorGroundColor{0.0f, 0.0f, 0.0f, 1.0f};
        math::vec4 actorHemiDir{0.0f, 1.0f, 0.0f, 1.0f};
        math::vec4 debugParams{0.0f, 0.0f, 0.0f, 0.0f};
    };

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
        bool autoExposure = true;
        float exposure = 1.0f;
        float exposureRefLuminance = 0.0876f;
        float exposureRefValue = 1.38f;
        float exposureStrength = 0.75f;
        float exposureMin = 0.4f;
        float exposureMax = 2.5f;
        float exposureSpeed = 1.5f;
    };
}
