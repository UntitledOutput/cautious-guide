#include "graphics/render.hpp"

#include "core/profiler.hpp"
#include "graphics/render_internal.hpp"
#include "graphics/shader_library.hpp"
#include "graphics/shader_watcher.hpp"
#include "platform/window.hpp"

#include <stb_image_write.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <future>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace graphics;
using namespace graphics::detail;

namespace
{
    Frustum extract_frustum(const math::mat4& m)
    {
        const math::vec4 r0{m[0].x, m[1].x, m[2].x, m[3].x};
        const math::vec4 r1{m[0].y, m[1].y, m[2].y, m[3].y};
        const math::vec4 r2{m[0].z, m[1].z, m[2].z, m[3].z};
        const math::vec4 r3{m[0].w, m[1].w, m[2].w, m[3].w};
        return {{r3 + r0, r3 - r0, r3 + r1, r3 - r1, r3 - r2, r3 + r2}};
    }

    bool aabb_visible(const Frustum& f, u32 planeCount, const math::mat4& model, math::vec3 bmin, math::vec3 bmax)
    {
        const math::vec3 le = (bmax - bmin) * 0.5f;
        const math::vec3 c = math::transform_point(model, (bmin + bmax) * 0.5f);
        const math::vec3 e{std::fabs(model[0].x) * le.x + std::fabs(model[1].x) * le.y + std::fabs(model[2].x) * le.z,
                           std::fabs(model[0].y) * le.x + std::fabs(model[1].y) * le.y + std::fabs(model[2].y) * le.z,
                           std::fabs(model[0].z) * le.x + std::fabs(model[1].z) * le.y + std::fabs(model[2].z) * le.z};

        for (u32 i = 0; i < planeCount; ++i)
        {
            const math::vec4& p = f.planes[i];
            const float d = p.x * c.x + p.y * c.y + p.z * c.z + p.w;
            const float r = std::fabs(p.x) * e.x + std::fabs(p.y) * e.y + std::fabs(p.z) * e.z;
            if (d + r < 0.0f)
                return false;
        }
        return true;
    }

    struct ObjectData
    {
        math::mat4 model;
        u32 jointOffset;
        u32 jointCount;
        u32 pad[2];
    };

    constexpr math::vec4 main_clear{0.1f, 0.1f, 0.12f, 1.0f};
}

class RenderMgr::GpuTimerAdapter final : public prof::GpuTimer
{
public:
    explicit GpuTimerAdapter(rhi::Device& d) : device(d) {}

    u32 create() override { return device.create_timestamp(); }

    void stamp(u32 query) override { device.commands().write_timestamp(query); }

    std::uint64_t read(u32 query) override
    {
        std::uint64_t ns = 0;
        device.timestamp_value(query, ns);
        return ns;
    }

    void destroy(u32 query) override { device.destroy_timestamp(query); }

private:
    rhi::Device& device;
};

class RenderMgr::VideoReadback final : public VideoRecorder::Readback
{
public:
    explicit VideoReadback(RenderMgr& r) : renderer(r) {}

    void begin(int width, int height, int slots) override
    {
        end();
        renderer.videoW = width;
        renderer.videoH = height;
        for (int i = 0; i < slots && i < int(renderer.videoSlots.size()); ++i)
        {
            renderer.videoSlots[size_t(i)].buffer = renderer.device->create_buffer(
                {std::uint64_t(width) * std::uint64_t(height) * 4, rhi::BufferUsage::TransferDst,
                 rhi::MemoryHint::Readback, "video readback"});
            renderer.videoSlots[size_t(i)].used = false;
        }
    }

    void capture(int slot) override
    {
        VideoSlot& s = renderer.videoSlots[size_t(slot)];
        if (!s.buffer || renderer.backbuffer == invalid_handle)
            return;
        const GpuRenderTarget& bb = renderer.targets[renderer.backbuffer];
        rhi::TextureRegion region;
        region.texture = renderer.textures[bb.colors[0]].id;
        region.width = u32(std::min(renderer.videoW, bb.width));
        region.height = u32(std::min(renderer.videoH, bb.height));
        renderer.device->commands().copy_texture_to_buffer(region, s.buffer, 0);
        s.used = true;
    }

    bool collect(int slot, std::span<std::uint8_t> out) override
    {
        VideoSlot& s = renderer.videoSlots[size_t(slot)];
        if (!s.buffer || !s.used)
            return false;
        renderer.device->read_buffer(s.buffer, 0, {reinterpret_cast<byte*>(out.data()), out.size()});
        s.used = false;
        return true;
    }

    void end() override
    {
        for (VideoSlot& s : renderer.videoSlots)
        {
            if (s.buffer)
                renderer.device->destroy(s.buffer);
            s = {};
        }
    }

private:
    RenderMgr& renderer;
};

RenderMgr::RenderMgr(const RenderConfiguration& config, Window& win) : window(win), cfg(config)
{
    drawCalls.reserve(1024);
    if (cfg.checkData)
        dataCheck = std::make_unique<DataCheck>();

    rhi::DeviceDesc dd;
    dd.backend = cfg.backend;
    dd.window = window.get_handle();
    dd.gpuPreference = cfg.gpuPreference;
    dd.vsync = cfg.vsync;
    dd.framesInFlight = cfg.framesInFlight;
    dd.shaderCache = cfg.shaderCache;
    dd.parallelShaders = cfg.parallelShaders;
#ifndef NDEBUG
    dd.debug = true;
#endif
    device = rhi::Device::create(dd);

    const rhi::DeviceCaps& caps = device->caps();
    materialStride = std::max<u32>(1024, caps.uniformAlignment);
    maxGroups = {caps.maxComputeGroups[0], caps.maxComputeGroups[1], caps.maxComputeGroups[2]};

    auto solid = [&](byte r, byte g, byte b)
    {
        const byte px[4] = {r, g, b, 255};
        return create_texture({1, 1, px, PixelFormat::RGBA8, false});
    };
    whiteTexture = solid(255, 255, 255);
    blackTexture = solid(0, 0, 0);
    normalTexture = solid(128, 128, 255);
    sceneColorTexture = create_texture({1, 1, {}, PixelFormat::RGBA8, true, false, false});
    sceneDepthTexture = create_texture({1, 1, {}, PixelFormat::RGBA8, true, false, false});
    uiBackdropTexture = solid(255, 255, 255);

    blackCube = create_cubemap(1);
    const std::vector<byte> zero(pixel_size(PixelFormat::RGBA16F), 0);
    for (u32 f = 0; f < 6; ++f)
        device->upload_texture(textures[blackCube].id, f, 0, zero);

    if (can_compile_shaders())
        shaderWatcher = std::make_unique<ShaderWatcher>();

    gpuTimer = std::make_unique<GpuTimerAdapter>(*device);
    prof::Profiler::get().set_gpu_timer(gpuTimer.get());
    videoReadback = std::make_unique<VideoReadback>(*this);
    video.set_readback(videoReadback.get());

    ensure_backbuffer(window.framebuffer_width(), window.framebuffer_height());
    device->imgui_new_frame();
}

RenderMgr::~RenderMgr()
{
    video.stop();
    video.set_readback(nullptr);
    prof::Profiler::get().set_gpu_timer(nullptr);
    shaderBuilds.clear();
    device->wait_idle();
}

u32 RenderMgr::push_joints(std::span<const math::mat4> joints)
{
    const u32 offset = u32(jointStaging.size());
    jointStaging.insert(jointStaging.end(), joints.begin(), joints.end());
    return offset;
}

void RenderMgr::submit_draw_call(const DrawCall& drawCall)
{
    if (drawCall.mesh >= meshes.size() || drawCall.material >= materials.size())
        throw std::runtime_error("draw call references a mesh or material that doesn't exist");
    if (drawCalls.size() >= cfg.maxDrawCalls)
        return;
    if (drawCall.instanceBuffer != invalid_handle && drawCall.instanceBuffer >= buffers.size())
        throw std::runtime_error("draw call references an instance buffer that doesn't exist");
    if (drawCall.instanceCount == 0)
        return;
    if (!meshes[drawCall.mesh].alive || !materials[drawCall.material].alive || !materials[drawCall.material].visible)
        return;
    if (drawCall.instanceBuffer != invalid_handle && !buffers[drawCall.instanceBuffer].id)
        return;

    drawCalls.push_back(drawCall);
}

void RenderMgr::screenshot(std::string filename)
{
    if (backbuffer == invalid_handle)
        return;
    const int width = backbufferW, height = backbufferH;
    std::vector<byte> rgba(size_t(width) * size_t(height) * 4);
    read_texture(targets[backbuffer].colors[0], rgba);

    if (screenshotWrite.valid())
        screenshotWrite.wait();
    screenshotWrite = std::async(
        std::launch::async,
        [filename = std::move(filename), width, height, rgba = std::move(rgba)]() mutable
        {
            const size_t n = size_t(width) * size_t(height);
            for (size_t i = 0; i < n; ++i)
                std::memmove(&rgba[i * 3], &rgba[i * 4], 3);
            stbi_flip_vertically_on_write(1);
            stbi_write_png(filename.c_str(), width, height, 3, rgba.data(), 0);
        });
}

bool RenderMgr::read_backbuffer_scaled(int width, int height, std::span<byte> rgba)
{
    if (backbuffer == invalid_handle || width <= 0 || height <= 0 || rgba.size() < size_t(width) * height * 4)
        return false;
    if (scaledCapture == invalid_handle || targets[scaledCapture].width != width ||
        targets[scaledCapture].height != height)
    {
        destroy_render_target(scaledCapture);
        scaledCapture = create_render_target({width, height, {PixelFormat::RGBA8Srgb}});
    }
    rhi::TextureRegion src, dst;
    src.texture = textures[targets[backbuffer].colors[0]].id;
    dst.texture = textures[targets[scaledCapture].colors[0]].id;
    device->commands().blit_texture(src, dst, rhi::Filter::Linear);
    read_texture(targets[scaledCapture].colors[0], rgba);
    return true;
}

int RenderMgr::material_int(MaterialHandle h, std::string_view name) const
{
    const Material& m = materials[h];
    const auto& params = shaders[m.shader].layout.params;
    const auto it = params.find(std::string(name));
    if (it == params.end())
        return 0;
    int v = 0;
    std::memcpy(&v, m.params.data() + it->second.offset, sizeof(int));
    return v;
}

void RenderMgr::match_smaller_shaders()
{
    // a reload can move everything around
    for (SmallerShader& s : smallerShaders)
    {
        const ShaderLayout& full = shaders[s.full].layout;
        const ShaderLayout& smaller = shaders[s.smaller].layout;
        s.checks.clear();
        s.textures.assign(smaller.samplers.size(), 0);
        s.usable = shaders[s.smaller].id && full.blockSize == smaller.blockSize;
        for (const auto& [name, value] : s.when)
        {
            const auto it = full.params.find(name);
            if (it == full.params.end())
                s.usable = false;
            else
                s.checks.emplace_back(it->second.offset, value);
        }

        for (const auto& [name, unit] : smaller.samplers)
        {
            const auto it = full.samplers.find(name);
            if (it == full.samplers.end())
                s.usable = false;
            else
                s.textures[unit] = it->second;
        }
    }
}

const RenderMgr::SmallerShader* RenderMgr::smaller_shader(const Material& m) const
{
    for (const SmallerShader& s : smallerShaders)
    {
        if (!s.usable || s.full != m.shader || (s.onlyShadows && !shadowPassActive))
            continue;
        const bool fits = std::ranges::all_of(s.checks,
                                              [&](const std::pair<u32, int>& check)
                                              {
                                                  int value = 0;
                                                  std::memcpy(&value, m.params.data() + check.first, sizeof(value));
                                                  return value == check.second;
                                              });
        if (fits)
            return &s;
    }
    return nullptr;
}

Frustum RenderMgr::cull_frustum() const
{
    return cullFrozen && !cullOffscreen ? frozenFrustum : extract_frustum(camera_.viewProjection);
}

bool RenderMgr::box_visible(const Frustum& frustum, const math::mat4& model, math::vec3 boundsMin,
                            math::vec3 boundsMax) const
{
    return !cullEnabled || aabb_visible(frustum, cullPlaneCount, model, boundsMin, boundsMax);
}

void RenderMgr::cull_draw_calls()
{
    const bool mainPass = !cullOffscreen;
    if (!cullEnabled)
    {
        if (mainPass)
            culledLastFrame = 0;
        return;
    }

    Frustum frustum = extract_frustum(camera_.viewProjection);
    if (mainPass)
    {
        if (cullFrozen)
            frustum = frozenFrustum;
        else
            frozenFrustum = frustum;
    }

    const size_t before = drawCalls.size();
    std::erase_if(drawCalls,
                  [&](const DrawCall& dc)
                  {
                      if (!dc.cull || dc.jointCount > 0 || dc.instanceCount != 1 || dc.instanceBuffer != invalid_handle)
                          return false;
                      if (mainPass && dc.target != invalid_handle ||
            dc.late)
                          return false;
                      if (materials[dc.material].state.background)
                          return false;
                      const GpuMesh& m = meshes[dc.mesh];
                      return !aabb_visible(frustum, cullPlaneCount, dc.model, m.boundsMin, m.boundsMax);
                  });

    if (mainPass)
        culledLastFrame = u32(before - drawCalls.size());
}

void RenderMgr::ensure_backbuffer(int w, int h, bool resizeDevice)
{
    w = std::max(w, 1);
    h = std::max(h, 1);
    if (resizeDevice && (w != deviceW || h != deviceH))
    {
        device->resize(u32(w), u32(h));
        deviceW = w;
        deviceH = h;
    }
    if (backbuffer != invalid_handle && w == backbufferW && h == backbufferH)
        return;
    destroy_render_target(backbuffer);
    backbuffer = create_render_target({w, h, {PixelFormat::RGBA8Srgb}, PixelFormat::Depth24Stencil8, main_clear});
    backbufferW = w;
    backbufferH = h;
}

void RenderMgr::begin_pass(RenderTargetHandle target, rhi::LoadOp load)
{
    end_pass();
    const GpuRenderTarget& t = targets[target];
    rhi::RenderPassDesc pass;
    passFormats = {};
    for (u32 c = 0; c < t.colors.size(); ++c)
    {
        rhi::ColorAttachment& a = pass.colors[c];
        a.texture = textures[t.colors[c]].id;
        a.load = load;
        a.clear = t.clearColor;
        passFormats.colors[c] = textures[t.colors[c]].format;
    }
    pass.colorCount = u8(t.colors.size());
    passFormats.colorCount = pass.colorCount;
    if (t.depth != invalid_handle)
    {
        pass.depth.texture = textures[t.depth].id;
        pass.depth.load = load == rhi::LoadOp::DontCare ? rhi::LoadOp::Clear : load;
        passFormats.depth = textures[t.depth].format;
    }
    device->commands().begin_render_pass(pass);
    passTarget = target;
    passOpen = true;
}

void RenderMgr::end_pass()
{
    if (!passOpen)
        return;
    device->commands().end_render_pass();
    passOpen = false;
}

void RenderMgr::bind_frame(const ShaderLayout& layout, const FrameData& fd)
{
    rhi::CommandBuffer& cmd = device->commands();
    if (layout.cameraSlot != no_slot)
        cmd.bind_uniform_buffer(layout.cameraSlot, fd.camera.buffer, fd.camera.offset, sizeof(CameraData));
    if (layout.sceneSlot != no_slot)
        cmd.bind_uniform_buffer(layout.sceneSlot, fd.scene.buffer, fd.scene.offset, fd.sceneBytes);
    if (layout.jointSlot != no_slot && fd.jointBytes)
        cmd.bind_storage_buffer(layout.jointSlot, fd.joints.buffer, fd.joints.offset, fd.jointBytes);
    if (!globalStorage.empty())
        for (const auto& [name, slot] : layout.storageBlocks)
            if (const auto it = globalStorage.find(name);
                it != globalStorage.end() && it->second < buffers.size() && buffers[it->second].id)
                cmd.bind_storage_buffer(slot, buffers[it->second].id, 0, 0);
}

void RenderMgr::flush()
{
    prof::Scope flushScope(offscreenDepth > 0 ? "offscreen_flush" : "flush");
    const std::string counterPrefix = offscreenDepth > 0 ? "offscreen." : "main.";
    prof::Profiler& profiler = prof::Profiler::get();
    std::optional<prof::Scope> prepareScope;
    prepareScope.emplace("prepare");

    rhi::CommandBuffer& cmd = device->commands();
    if (offscreenDepth == 0)
    {
        const bool sized = !pendingScreenshot.empty() && captureW > 0 && captureH > 0;
        if (sized)
            ensure_backbuffer(captureW, captureH, false);
        else
        {
            const int width = window.framebuffer_width(), height = window.framebuffer_height();
            if (width != deviceW || height != deviceH)
                ensure_backbuffer(width, height);
            const bool full = renderScale == 1.0f || video.recording() || !pendingScreenshot.empty() ||
                              !pendingEditorScreenshot.empty() || !presentView.identity();
            const float scale = full ? 1.0f : std::clamp(renderScale, 0.25f, 1.0f);
            ensure_backbuffer(int(std::lround(float(width) * scale)), int(std::lround(float(height) * scale)), false);
        }
    }

    FrameData fd;
    fd.camera = device->allocate_transient(sizeof(CameraData), rhi::BufferUsage::Uniform);
    std::memcpy(fd.camera.cpu, &camera_, sizeof(CameraData));
    fd.sceneBytes = std::max<std::uint64_t>(sceneUniforms.size(), min_scene_uniform_bytes);
    fd.scene = device->allocate_transient(fd.sceneBytes, rhi::BufferUsage::Uniform);
    std::memset(fd.scene.cpu, 0, size_t(fd.sceneBytes));
    if (!sceneUniforms.empty())
        std::memcpy(fd.scene.cpu, sceneUniforms.data(), sceneUniforms.size());
    if (sceneUniformPatch)
    {
        SceneUniformContext context;
        context.shadowPass = shadowPassActive;
        context.postEnabled = post_.enabled && postComposite != invalid_handle;
        sceneUniformPatch({static_cast<byte*>(fd.scene.cpu), size_t(fd.sceneBytes)}, context);
    }

    upload_materials();
    cull_draw_calls();
    std::sort(drawCalls.begin(), drawCalls.end(),
              [this](const DrawCall& a, const DrawCall& b)
              {
                  if (a.target != b.target)
                      return a.target < b.target;
                  if (a.late != b.late && a.target == invalid_handle)
                      return b.late;
                  const auto pass = [this](const DrawCall& d)
                  {
                      const RenderState& s = materials[d.material].state;
                      return s.background ? -1 : (s.decal ? 1 : (s.blend ? 2 : (s.sceneColor ? 3 : 0)));
                  };
                  if (const int pa = pass(a), pb = pass(b); pa != pb)
                      return pa < pb;
                  if (a.order != b.order)
                      return a.order < b.order;
                  if (a.instanceBuffer != b.instanceBuffer)
                      return a.instanceBuffer < b.instanceBuffer;
                  if (a.material != b.material)
                      return a.material < b.material;
                  return meshes[a.mesh].fmt < meshes[b.mesh].fmt;
              });

    const u32 count = u32(drawCalls.size());
    fd.objectStride = u32(align_up(sizeof(ObjectData), device->caps().uniformAlignment));
    if (count > 0)
    {
        fd.objects = device->allocate_transient(std::uint64_t(count) * fd.objectStride, rhi::BufferUsage::Uniform);
        byte* dst = static_cast<byte*>(fd.objects.cpu);
        for (u32 i = 0; i < count; ++i)
        {
            const ObjectData od{drawCalls[i].model, drawCalls[i].jointOffset, drawCalls[i].jointCount, {}};
            std::memcpy(dst + size_t(i) * fd.objectStride, &od, sizeof(od));
        }
    }

    if (!jointStaging.empty())
    {
        fd.jointBytes = jointStaging.size() * sizeof(math::mat4);
        fd.joints = device->allocate_transient(fd.jointBytes, rhi::BufferUsage::Storage);
        std::memcpy(fd.joints.cpu, jointStaging.data(), fd.jointBytes);
    }

    const int vw = backbufferW, vh = backbufferH;

    profiler.count(counterPrefix + "draw_calls", double(count));
    profiler.count(counterPrefix + "joint_matrices", double(jointStaging.size()));
    {
        double triangles = 0.0, instances = 0.0;
        for (const DrawCall& dc : drawCalls)
        {
            triangles += double(meshes[dc.mesh].idx / 3) * double(dc.instanceCount);
            instances += double(dc.instanceCount);
        }
        profiler.count(counterPrefix + "triangles", triangles);
        profiler.count(counterPrefix + "instances", instances);
    }
    prepareScope.reset();
    std::optional<prof::Scope> drawScope;
    std::optional<prof::GpuScope> drawGpuScope;
    drawScope.emplace("draws");
    drawGpuScope.emplace(offscreenDepth > 0 ? "offscreen_draws" : "scene_draws");

    postActive = post_.enabled && postComposite != invalid_handle && vw > 0 && vh > 0;
    if (postActive)
    {
        ensure_post_targets(vw, vh);
        ensure_late_target();
    }

    const RenderTargetHandle mainTarget = postActive ? hdrTarget : backbuffer;
    prepare_pipelines(drawCalls, mainTarget);
    rhi::PipelineId curPipeline;
    u32 curShader = invalid_handle;
    u32 curMaterial = UINT32_MAX;
    u32 curTarget = UINT32_MAX;
    bool fresh = true;
    bool dispatched = false;
    bool sceneCopied = false;
    bool readsColor = false;
    bool readsDepth = false;
    for (const DrawCall& dc : drawCalls)
        if (dc.target == invalid_handle)
        {
            readsColor |= materials[dc.material].state.sceneColor;
            readsDepth |= materials[dc.material].state.sceneDepth;
        }
    bool mainBound = false;
    bool postDone = false;
    rhi::BufferId curInstances;

    const auto finish_picture = [&](const char* next)
    {
        end_pass();
        drawGpuScope.reset();
        drawScope.reset();
        if (postActive)
        {
            prof::Scope postScope("post");
            prof::GpuScope postGpu("post");
            run_post(fd);
        }
        postDone = true;
        if (next)
        {
            drawScope.emplace(next);
            drawGpuScope.emplace(next);
        }
    };

    match_smaller_shaders();
    const auto depth_comes_first = [this](const DrawCall& dc)
    {
        if (depthFirstShader == invalid_handle || shadowMaterial == invalid_handle || dc.target != invalid_handle ||
            dc.late)
            return false;
        const Material& m = materials[dc.material];
        const RenderState& s = m.state;
        if (m.shader != depthFirstShader || s.background || s.decal || s.blend || s.sceneColor || s.wireframe)
            return false;

        // these can leave holes
        return s.depthWrite && !s.noDepthTest && dc.jointCount == 0 && material_int(dc.material, "alpha_test") == 0 &&
               material_int(dc.material, "see_through") == 0;
    };
    const auto draw_depth_first = [&]
    {
        prof::GpuScope depthGpu("depth_first");
        const ShaderHandle depthShader = materials[shadowMaterial].shader;
        const ShaderLayout& layout = shaders[depthShader].layout;
        bool bound = false;
        rhi::PipelineId last;
        for (u32 i = 0; i < count; ++i)
        {
            const DrawCall& dc = drawCalls[i];
            if (!depth_comes_first(dc))
                continue;
            const GpuMesh& mesh = meshes[dc.mesh];
            const rhi::PipelineId pso =
                pipeline(key_for(depthShader, LayoutKind::Mesh, mesh.fmt, materials[dc.material].state, true));
            if (!pso)
                continue;
            if (pso != last)
                cmd.set_pipeline(last = pso);
            if (!bound)
                bind_frame(layout, fd);
            bound = true;

            cmd.bind_uniform_buffer(layout.objectSlot, fd.objects.buffer,
                                    fd.objects.offset + std::uint64_t(i) * fd.objectStride, sizeof(ObjectData));
            const FormatPool& pool = pools.at(mesh.fmt);
            cmd.set_vertex_buffer(pool.vbo, 0);
            cmd.set_index_buffer(pool.ibo, rhi::IndexType::U32);
            cmd.draw_indexed(mesh.idx, dc.instanceCount, mesh.first_idx, int(mesh.base_vtx));
        }
    };

    for (u32 i = 0; i < count; ++i)
    {
        const DrawCall& dc = drawCalls[i];
        const GpuMesh& mesh = meshes[dc.mesh];

        if (dc.target == invalid_handle && !dispatched)
        {
            end_pass();
            drawGpuScope.reset();
            {
                prof::GpuScope dispatchGpu("dispatches");
                run_dispatches();
            }
            drawGpuScope.emplace("scene_draws");
            dispatched = true;
            begin_pass(mainTarget, rhi::LoadOp::Clear);
            if (depthFirstShader != invalid_handle)
                draw_depth_first();
            mainBound = true;
            curTarget = invalid_handle;
            fresh = true;
        }

        if (dc.target != curTarget)
        {
            begin_pass(dc.target, rhi::LoadOp::Clear);
            curTarget = dc.target;
            fresh = true;
        }

        const bool late = dc.late && dc.target == invalid_handle;
        if (late && !postDone)
        {
            finish_picture("late_draws");
            begin_pass(postActive ? lateTarget : backbuffer, rhi::LoadOp::Load);
            fresh = true;
        }

        const RenderState& wanted = materials[dc.material].state;
        if (dc.target == invalid_handle && !sceneCopied && (wanted.sceneColor || wanted.sceneDepth))
        {
            if (readsColor)
                copy_scene_color(mainTarget);
            if (readsDepth)
                copy_scene_depth(mainTarget);
            begin_pass(late && postActive ? lateTarget : mainTarget, rhi::LoadOp::Load);
            sceneCopied = true;
            fresh = true;
        }

        if (fresh)
        {
            curPipeline = {};
            curShader = invalid_handle;
            curMaterial = UINT32_MAX;
            curInstances = {};
            fresh = false;
        }

        const Material& material = materials[dc.material];
        const SmallerShader* smaller = smaller_shader(material);
        const ShaderHandle shaderHandle = smaller ? smaller->smaller : material.shader;
        const GpuShader& shader = shaders[shaderHandle];
        PipelineKey key =
            key_for(shaderHandle, LayoutKind::Mesh, mesh.fmt, material.state, !material.state.noDepthTest);
        if (depth_comes_first(dc))
        {
            key.depthDone = true;
            key.state.depthWrite = false;
        }
        const rhi::PipelineId pso = pipeline(key);
        if (!pso)
            continue;
        if (pso != curPipeline)
        {
            cmd.set_pipeline(pso);
            curPipeline = pso;
        }
        if (shaderHandle != curShader)
        {
            bind_frame(shader.layout, fd);
            bind_named_samplers(shader.layout);
            curShader = shaderHandle;
            curMaterial = UINT32_MAX;
            curInstances = {};
        }
        if (dc.material != curMaterial)
        {
            if (!material.params.empty() && shader.layout.paramSlot != no_slot)
                cmd.bind_uniform_buffer(shader.layout.paramSlot, materialBuffer, material.gpuOffset,
                                        material.params.size());
            const u32 units = u32(smaller ? smaller->textures.size() : material.textures.size());
            for (u32 unit = 0; unit < units; ++unit)
                bind_texture_index(shader.layout, unit, material.textures[smaller ? smaller->textures[unit] : unit],
                                   {});
            curMaterial = dc.material;
        }

        if (shader.layout.objectSlot != no_slot)
            cmd.bind_uniform_buffer(shader.layout.objectSlot, fd.objects.buffer,
                                    fd.objects.offset + std::uint64_t(i) * fd.objectStride, sizeof(ObjectData));

        const BufferHandle instances = dc.instanceBuffer != invalid_handle ? dc.instanceBuffer : material.storage;
        if (instances != invalid_handle && instances < buffers.size() && shader.layout.instanceSlot != no_slot &&
            buffers[instances].id != curInstances)
        {
            curInstances = buffers[instances].id;
            cmd.bind_storage_buffer(shader.layout.instanceSlot, curInstances, 0, 0);
        }

        const FormatPool& pool = pools.at(mesh.fmt);
        cmd.set_vertex_buffer(pool.vbo, 0);
        cmd.set_index_buffer(pool.ibo, rhi::IndexType::U32);
        cmd.draw_indexed(mesh.idx, dc.instanceCount, mesh.first_idx, int(mesh.base_vtx));
    }

    end_pass();
    drawGpuScope.reset();
    drawScope.reset();

    if (mainBound && !postDone)
        finish_picture(nullptr);
    else if (offscreenDepth == 0 && !mainBound)
    {
        begin_pass(backbuffer, rhi::LoadOp::Clear);
        end_pass();
    }

    if (offscreenDepth == 0)
    {
        copy_captured_frame();
        prof::Scope uiScope("ui");
        prof::GpuScope uiGpu("ui");
        profiler.count("main.ui_batches", double(uiBatches.size()));
        render_ui(fd);
    }

    if (!dispatched)
    {
        prof::Scope dispatchScope("dispatches");
        prof::GpuScope dispatchGpu("dispatches");
        run_dispatches();
    }
    if (offscreenDepth > 0)
    {
        drawCalls.clear();
        jointStaging.clear();
        return;
    }
    if (dataCheck)
        check_data(fd);
    if (!pendingScreenshot.empty())
    {
        screenshot(pendingScreenshot);
        pendingScreenshot.clear();
        captureW = captureH = 0;
    }

    if (video.recording())
        video.capture();

    drawCalls.clear();
    postDraws.clear();
    radialBlurs.clear();
    jointStaging.clear();
}

void RenderMgr::present_transformed(rhi::TextureRegion src, rhi::TextureRegion dst)
{
    rhi::CommandBuffer& cmd = device->commands();
    rhi::RenderPassDesc clear;
    clear.colorCount = 1;
    clear.colors[0].texture = dst.texture;
    clear.colors[0].load = rhi::LoadOp::Clear;
    clear.colors[0].clear = presentView.background;
    cmd.begin_render_pass(clear);
    cmd.end_render_pass();

    const float w = float(backbufferW), h = float(backbufferH);
    const float scale = std::max(presentView.scale, 0.01f);
    const float left = presentView.offset.x * w, top = presentView.offset.y * h;
    const float sx0 = std::round(std::clamp(-left / scale, 0.0f, w)), sx1 = std::round(std::clamp((w - left) / scale, 0.0f, w));
    const float sy0 = std::round(std::clamp(-top / scale, 0.0f, h)), sy1 = std::round(std::clamp((h - top) / scale, 0.0f, h));
    const float dx0 = std::round(std::clamp(left + sx0 * scale, 0.0f, w)), dx1 = std::round(std::clamp(left + sx1 * scale, 0.0f, w));
    const float dy0 = std::round(std::clamp(top + sy0 * scale, 0.0f, h)), dy1 = std::round(std::clamp(top + sy1 * scale, 0.0f, h));
    if (sx1 <= sx0 || sy1 <= sy0 || dx1 <= dx0 || dy1 <= dy0)
        return;
    const bool bottomUp = device->backend() != rhi::Backend::Metal;
    src.x = u32(sx0);
    src.y = u32(bottomUp ? h - sy1 : sy0);
    src.width = u32(sx1 - sx0);
    src.height = u32(sy1 - sy0);
    dst.x = u32(dx0);
    dst.y = u32(bottomUp ? h - dy1 : dy0);
    dst.width = u32(dx1 - dx0);
    dst.height = u32(dy1 - dy0);
    cmd.blit_texture(src, dst, scale < 1.0f ? rhi::Filter::Linear : rhi::Filter::Nearest);
}

void RenderMgr::render_imgui()
{
    const rhi::TextureId swap = device->swapchain_texture();
    const bool editorShot = !pendingEditorScreenshot.empty() && backbuffer != invalid_handle;
    if (editorShot)
    {
        device->imgui_render(textures[targets[backbuffer].colors[0]].id);
        screenshot(std::move(pendingEditorScreenshot));
        pendingEditorScreenshot.clear();
    }
    if (swap && backbuffer != invalid_handle)
    {
        rhi::TextureRegion src, dst;
        src.texture = textures[targets[backbuffer].colors[0]].id;
        dst.texture = swap;
        if (presentView.identity())
            device->commands().blit_texture(
                src, dst, backbufferW == deviceW && backbufferH == deviceH ? rhi::Filter::Nearest : rhi::Filter::Linear);
        else
            present_transformed(src, dst);
    }
    if (!editorShot)
        device->imgui_render(swap);
}

void RenderMgr::present()
{
    device->present();
    device->imgui_new_frame();
}

std::uint64_t RenderMgr::imgui_texture(TextureHandle h) const
{
    if (!texture_alive(h))
        return 0;
    return device->imgui_texture(textures[h].id);
}

bool RenderMgr::frame_complete(std::uint64_t serial)
{
    if (serial >= device->frame_serial())
        return false;
    return device->completed_serial() >= serial;
}

bool RenderMgr::has_global_texture(std::string_view sampler) const
{
    return globalTextures.contains(std::string(sampler));
}

TextureHandle RenderMgr::default_texture(std::string_view sampler) const
{
    if (auto it = globalTextures.find(std::string(sampler)); it != globalTextures.end())
        return it->second;
    if (sampler.starts_with("env"))
        return blackCube;
    if (sampler.starts_with("_n"))
        return normalTexture;
    if (sampler.starts_with("_e"))
        return blackTexture;
    return whiteTexture;
}

RenderMgr::FormatPool& RenderMgr::get_pool(VertexFormat fmt)
{
    if (auto it = pools.find(fmt); it != pools.end())
        return it->second;

    if (!((fmt & VertexFormat::Position) == VertexFormat::Position))
        throw std::runtime_error("vertex format has no position");

    FormatPool pool;
    pool.vertexCap = initial_vertex_cap;
    pool.indexCap = initial_index_cap;
    pool.vbo =
        device->create_buffer({std::uint64_t(pool.vertexCap) * sizeof(Vertex),
                               rhi::BufferUsage::Vertex | rhi::BufferUsage::TransferDst | rhi::BufferUsage::TransferSrc,
                               rhi::MemoryHint::GpuOnly, "vertex pool"});
    pool.ibo =
        device->create_buffer({std::uint64_t(pool.indexCap) * sizeof(u32),
                               rhi::BufferUsage::Index | rhi::BufferUsage::TransferDst | rhi::BufferUsage::TransferSrc,
                               rhi::MemoryHint::GpuOnly, "index pool"});
    return pools.emplace(fmt, pool).first->second;
}

void RenderMgr::upload_materials()
{
    constexpr size_t joined_gap = 4;
    double uploaded = 0.0;
    size_t first = 0, last = 0;
    const auto send = [&]
    {
        if (first == last)
            return;
        materialStaging.assign((last - first) * materialStride, byte(0));
        for (size_t i = first; i < last; ++i)
            std::copy(materials[i].params.begin(), materials[i].params.end(),
                      materialStaging.begin() + std::ptrdiff_t((i - first) * materialStride));
        device->update_buffer(materialBuffer, first * materialStride, materialStaging);
    };
    for (size_t i = 0; i < materials.size(); ++i)
    {
        Material& m = materials[i];
        if (!m.dirty || m.params.empty())
            continue;
        if (first == last || i - last > joined_gap)
        {
            send();
            first = i;
        }
        last = i + 1;
        m.dirty = false;
        uploaded += 1.0;
    }
    send();
    prof::Profiler::get().count("materials_uploaded", uploaded);
}
