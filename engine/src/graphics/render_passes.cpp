#include "core/profiler.hpp"
#include "graphics/render.hpp"

#include <functional>
#include <vector>

using namespace graphics;

void RenderMgr::capture_cubemap(TextureHandle cube, math::vec3 position, float zNear, float zFar,
                                const std::function<void()>& submit)
{
    const int size = textures[cube].size;
    if (cubeCaptureTarget == invalid_handle || cubeCaptureSize != size)
    {
        destroy_render_target(cubeCaptureTarget);
        cubeCaptureTarget =
            create_render_target({size, size, {PixelFormat::RGBA16F}, PixelFormat::Depth32F, {0, 0, 0, 1}});
        cubeCaptureSize = size;
    }

    static const math::vec3 dirs[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    static const math::vec3 ups[6] = {{0, -1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {0, -1, 0}, {0, -1, 0}};

    std::vector<DrawCall> pendingDraws = std::move(drawCalls);
    std::vector<math::mat4> pendingJoints = std::move(jointStaging);
    std::vector<ComputeDispatch> pendingDispatches = std::move(dispatches);
    drawCalls.clear();
    jointStaging.clear();
    dispatches.clear();

    const CameraData saved = camera_;
    const auto bound = [&](const char* name)
    {
        auto it = globalTextures.find(name);
        return it != globalTextures.end() ? it->second : invalid_handle;
    };
    const TextureHandle savedEnv = bound("envCube");
    const TextureHandle savedInk = bound("envCubeInk");
    set_global_texture("envCube", blackCube);
    set_global_texture("envCubeInk", blackCube);
    const math::mat4 proj = math::perspective(math::radians(90.0f), 1.0f, zNear, zFar);
    const TextureHandle src = targets[cubeCaptureTarget].colors[0];
    cullOffscreen = true;
    for (int f = 0; f < 6; ++f)
    {
        camera_.view = math::look_at(position, position + dirs[f], ups[f]);
        camera_.projection = proj;
        camera_.viewProjection = proj * camera_.view;
        camera_.position = {position.x, position.y, position.z, 1.0f};

        submit();
        for (auto& dc : drawCalls)
            dc.target = cubeCaptureTarget;
        prof::Scope cubeScope("cube_face");
        prof::GpuScope cubeGpu("cube_face");
        ++offscreenDepth;
        flush();
        --offscreenDepth;

        rhi::TextureRegion from, to;
        from.texture = textures[src].id;
        from.width = u32(size);
        from.height = u32(size);
        to.texture = textures[cube].id;
        to.slice = u32(f);
        device->commands().copy_texture(from, to);
    }
    cullOffscreen = false;

    camera_ = saved;
    const auto restore = [&](const char* name, TextureHandle h)
    {
        if (h == invalid_handle)
            globalTextures.erase(name);
        else
            set_global_texture(name, h);
    };
    restore("envCube", savedEnv);
    restore("envCubeInk", savedInk);
    drawCalls = std::move(pendingDraws);
    jointStaging = std::move(pendingJoints);
    dispatches = std::move(pendingDispatches);

    device->commands().generate_mipmaps(textures[cube].id);
}

void RenderMgr::render_shadow_map(RenderTargetHandle target, const CameraData& lightView,
                                  const std::function<void()>& submit)
{
    std::vector<DrawCall> pendingDraws = std::move(drawCalls);
    std::vector<math::mat4> pendingJoints = std::move(jointStaging);
    std::vector<ComputeDispatch> pendingDispatches = std::move(dispatches);
    drawCalls.clear();
    jointStaging.clear();
    dispatches.clear();

    const auto bound = globalTextures.find("shadowMap");
    const TextureHandle shadowTex = bound != globalTextures.end() ? bound->second : invalid_handle;
    if (shadowTex != invalid_handle)
        set_global_texture("shadowMap", whiteTexture);

    const CameraData savedCamera = camera_;
    const SceneLighting savedLighting = lighting_;
    camera_ = lightView;
    lighting_.shadowParams.x = 0.0f;

    lighting_.shadowParams.x = 0.0f;
    cullOffscreen = true;
    cullPlaneCount = 5;

    submit();
    std::erase_if(drawCalls,
                  [&](const DrawCall& dc)
                  {
                      const RenderState& s = materials[dc.material].state;
                      return !dc.castShadow || s.background || s.blend || s.sceneColor || s.decal;
                  });
    if (shadowMaterial != invalid_handle)
        for (auto& dc : drawCalls)
            if (material_int(dc.material, "alpha_test") == 0)
                dc.material = shadowMaterial;
    for (auto& dc : drawCalls)
        dc.target = target;
    prof::Scope shadowScope("shadow_map");
    prof::GpuScope shadowGpu("shadow_map");
    ++offscreenDepth;
    flush();
    --offscreenDepth;

    cullOffscreen = false;
    cullPlaneCount = 6;

    camera_ = savedCamera;
    lighting_ = savedLighting;
    if (shadowTex != invalid_handle)
        set_global_texture("shadowMap", shadowTex);

    drawCalls = std::move(pendingDraws);
    jointStaging = std::move(pendingJoints);
    dispatches = std::move(pendingDispatches);
}
