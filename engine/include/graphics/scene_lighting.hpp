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

        math::vec4 sunSpecular{1.0f, 1.0f, 1.0f, 0.0f};
        math::vec4 sunBackside{0.0f, 0.0f, 0.0f, 0.0f};
        math::vec4 ambientColor{0.0f, 0.0f, 0.0f, 0.0f};
        math::vec4 shadowLightDir{0.0f, 1.0f, 0.0f, 0.0f};
        math::vec4 fogColors[4]{};
        math::vec4 fogRanges[4]{};
        math::vec4 fogDirs[4]{};
        math::vec4 lightScales{1.0f, 1.0f, 1.0f, 1.0f};
        math::vec4 lmapStage{1.0f, 1.0f, 1.0f, 0.0f};
        math::vec4 lmapStageMip1{1.0f, 0.0f, 1.0f, 0.0f};
        math::vec4 lmapActor{1.0f, 1.0f, 1.0f, 0.0f};
        math::vec4 lmapActorMip1{1.0f, 0.0f, 1.0f, 0.0f};
        math::vec4 rimStage{1.0f, 1.0f, 2.0f, 0.0f};
        math::vec4 rimActor{0.6f, 0.5f, 1.0f, 0.0f};
        math::vec4 rimStageLight{0.0f, 1.0f, 0.0f, 0.0f};
        math::vec4 rimActorLight{0.0f, 1.0f, 0.0f, 0.0f};
        math::vec4 rimStageColor{0.0f, 0.0f, 0.0f, 0.0f};
        math::vec4 rimActorColor{0.0f, 0.0f, 0.0f, 0.0f};
        math::mat4 projShadowMtx[2]{math::mat4::identity(), math::mat4::identity()};
        math::vec4 projShadowUvA[2]{};
        math::vec4 projShadowUvB[2]{};
        math::vec4 projShadowBright[2]{};
        math::vec4 sealDir{0.0f, -1.0f, 0.0f, 0.0f};
        math::vec4 sealParams{10.0f, 0.0f, 0.0f, 1000.0f};
        math::vec4 sealColor{0.75f, 0.75f, 0.75f, 0.25f};
        math::vec4 ccHue{0.0f, 0.0f, 0.0f, 0.0f};
        math::vec4 ccOffset1{0.0f, 0.0f, 0.0f, 1.0f};
        math::vec4 ccOffset2{0.0f, 0.0f, 0.0f, 1.0f};
        math::vec4 ccLevel2{1.0f, 1.0f, 1.0f, 1.0f};
        math::vec4 ccMul{1.0f, 1.0f, 1.0f, 0.0f};
        math::vec4 envParams{1.0f, 1.0f, 0.0f, 0.0f};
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