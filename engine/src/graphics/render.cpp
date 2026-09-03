#include "graphics/render.hpp"

#include "core/profiler.hpp"
#include "graphics/gl_internal.hpp"

#include <glad/glad.h>

#include <stb_image_write.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <cmath>

using namespace graphics;
using namespace graphics::gl;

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
}

GpuShader::~GpuShader() { glDeleteProgram(handle); }

GpuShader::GpuShader(GpuShader&& o) noexcept : layout(std::move(o.layout)), handle(std::exchange(o.handle, 0)) {}

GpuShader& GpuShader::operator=(GpuShader&& o) noexcept
{
    if (this != &o)
    {
        glDeleteProgram(handle);
        handle = std::exchange(o.handle, 0);
        layout = std::move(o.layout);
    }
    return *this;
}

GpuShader::GpuShader(u32 handle) : handle(handle) {}

RenderMgr::RenderMgr(const RenderConfiguration& cfg)
{
    drawCalls.reserve(1024);

    GLint align = 0;
    glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &align);
    materialStride = std::max<u32>(1024, u32(align));

    cameraBuffer = make_buffer(sizeof(CameraData));
    glBindBufferBase(GL_UNIFORM_BUFFER, camera_binding, cameraBuffer);

    sceneBuffer = make_buffer(sizeof(SceneLighting));
    glBindBufferBase(GL_UNIFORM_BUFFER, scene_binding, sceneBuffer);

    auto solid = [&](byte r, byte g, byte b)
    {
        const byte px[4] = {r, g, b, 255};
        return create_texture({1, 1, px, GL_RGBA});
    };
    whiteTexture = solid(255, 255, 255);
    blackTexture = solid(0, 0, 0);
    normalTexture = solid(128, 128, 255);
    sceneColorTexture = create_texture({1, 1, {}, GL_RGBA, true, false, false});
    glEnable(GL_FRAMEBUFFER_SRGB);

    GLint g[3];
    for (GLuint i = 0; i < 3; ++i)
        glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_COUNT, i, &g[i]);
    maxGroups = {u32(g[0]), u32(g[1]), u32(g[2])};

    glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
    blackCube = create_cubemap(1);
    const float zero[4] = {0, 0, 0, 0};
    glClearTexImage(textures[blackCube].handle, 0, GL_RGBA, GL_FLOAT, zero);
}

RenderMgr::~RenderMgr()
{
    for (auto& entry : pools)
    {
        FormatPool& pool = entry.second;
        glDeleteVertexArrays(1, &pool.vao);
        glDeleteBuffers(1, &pool.vbo);
        glDeleteBuffers(1, &pool.ibo);
    }

    for (GpuBuffer& b : buffers)
        glDeleteBuffers(1, &b.handle);
    glDeleteBuffers(1, &computeParamsBuffer);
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
    if (!meshes[drawCall.mesh].alive || !materials[drawCall.material].alive)
        return;
    if (drawCall.instanceBuffer != invalid_handle && buffers[drawCall.instanceBuffer].handle == 0)
        return;

    drawCalls.push_back(drawCall);
}

void RenderMgr::screenshot(std::string filename)
{
    GLint viewport[4];
    glGetIntegerv(GL_VIEWPORT, viewport);

    int x = viewport[0];
    int y = viewport[1];
    int width = viewport[2];
    int height = viewport[3];

    char* data = (char*)malloc((size_t)(width * height * 3));

    if (!data)
        return;

    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(x, y, width, height, GL_RGB, GL_UNSIGNED_BYTE, data);

    stbi_flip_vertically_on_write(1);
    stbi_write_png(filename.c_str(), width, height, 3, data, 0);

    free(data);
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
                      if (mainPass && dc.target != invalid_handle)
                          return false;
                      if (materials[dc.material].state.background)
                          return false;
                      const GpuMesh& m = meshes[dc.mesh];
                      return !aabb_visible(frustum, cullPlaneCount, dc.model, m.boundsMin, m.boundsMax);
                  });

    if (mainPass)
        culledLastFrame = u32(before - drawCalls.size());
}

void RenderMgr::flush()
{
    prof::Scope flushScope(offscreenDepth > 0 ? "offscreen_flush" : "flush");
    const std::string counterPrefix = offscreenDepth > 0 ? "offscreen." : "main.";
    prof::Profiler& profiler = prof::Profiler::get();
    std::optional<prof::Scope> prepareScope;
    prepareScope.emplace("prepare");
    lighting_.postParams.x = (post_.enabled && postComposite != invalid_handle) ? 1.0f : 0.0f;
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glClearColor(0.1f, 0.1f, 0.12f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    upload(cameraBuffer, 0, sizeof(CameraData), &camera_);
    upload(sceneBuffer, 0, sizeof(SceneLighting), &lighting_);
    upload_materials();
    cull_draw_calls();
    std::sort(drawCalls.begin(), drawCalls.end(),
              [this](const DrawCall& a, const DrawCall& b)
              {
                  if (a.target != b.target)
                      return a.target < b.target;
                  const auto pass = [this](const DrawCall& d)
                  {
                      const RenderState& s = materials[d.material].state;
                      return s.background ? -1 : (s.decal ? 1 : (s.blend ? 2 : (s.sceneColor ? 3 : 0)));
                  };
                  if (const int pa = pass(a), pb = pass(b); pa != pb)
                      return pa < pb;
                  if (a.instanceBuffer != b.instanceBuffer)
                      return a.instanceBuffer < b.instanceBuffer;
                  if (a.material != b.material)
                      return a.material < b.material;
                  return meshes[a.mesh].fmt < meshes[b.mesh].fmt;
              });

    const u32 count = u32(drawCalls.size());
    if (count > objectCap)
    {
        if (objectBuffer)
            glDeleteBuffers(1, &objectBuffer);
        objectCap = grow_cap(std::max(objectCap, 256u), count);
        objectBuffer = make_buffer(GLsizeiptr(objectCap) * materialStride);
    }

    objectStaging.resize(size_t(count) * materialStride);
    for (u32 i = 0; i < count; ++i)
    {
        const ObjectData od{drawCalls[i].model, drawCalls[i].jointOffset, drawCalls[i].jointCount, {}};
        std::memcpy(objectStaging.data() + size_t(i) * materialStride, &od, sizeof(od));
    }
    upload(objectBuffer, 0, GLsizeiptr(objectStaging.size()), objectStaging.data());

    if (!jointStaging.empty())
    {
        const u32 needed = u32(jointStaging.size());
        if (needed > jointCap)
        {
            if (jointBuffer)
                glDeleteBuffers(1, &jointBuffer);
            jointCap = grow_cap(std::max(jointCap, 1024u), needed);
            jointBuffer = make_buffer(GLsizeiptr(jointCap) * sizeof(math::mat4));
        }
        upload(jointBuffer, 0, GLsizeiptr(needed) * sizeof(math::mat4), jointStaging.data());
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, joint_binding, jointBuffer);
    }

    GLint windowViewport[4];
    glGetIntegerv(GL_VIEWPORT, windowViewport);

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

    postActive = post_.enabled && postComposite != invalid_handle && windowViewport[2] > 0 && windowViewport[3] > 0;
    if (postActive)
        ensure_post_targets(windowViewport[2], windowViewport[3]);

    u32 curProgram = 0;
    u32 curVao = 0;
    u32 curMaterial = UINT32_MAX;
    u32 curTarget = invalid_handle;
    RenderState curState{};
    bool firstState = true;
    bool dispatched = false;
    bool sceneCopied = false;
    bool mainBound = false;

    for (u32 i = 0; i < count; ++i)
    {
        const DrawCall& dc = drawCalls[i];
        const GpuMesh& mesh = meshes[dc.mesh];

        if (dc.target == invalid_handle && !dispatched)
        {
            drawGpuScope.reset();
            {
                prof::GpuScope dispatchGpu("dispatches");
                run_dispatches();
            }
            drawGpuScope.emplace("scene_draws");
            dispatched = true;
            curProgram = 0;
            bind_main_target(windowViewport);
            mainBound = true;
            curTarget = invalid_handle;
            firstState = true;
        }

        if (dc.target != curTarget)
        {
            const GpuRenderTarget& t = targets[dc.target];
            glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
            glViewport(0, 0, t.width, t.height);

            glDepthMask(GL_TRUE);
            for (u32 c = 0; c < t.colors.size(); ++c)
                glClearBufferfv(GL_COLOR, GLint(c), &t.clearColor.x);
            if (t.depth != invalid_handle)
            {
                const float one = 1.0f;
                glClearBufferfv(GL_DEPTH, 0, &one);
            }

            firstState = true;
            curTarget = dc.target;
        }

        if (dc.target == invalid_handle && !sceneCopied && materials[dc.material].state.sceneColor)
        {
            if (postActive)
                copy_scene_color(0, 0, postW, postH, GL_RGBA16F);
            else
                copy_scene_color(windowViewport[0], windowViewport[1], windowViewport[2], windowViewport[3],
                                 GL_SRGB8_ALPHA8);
            sceneCopied = true;
            curMaterial = UINT32_MAX;
        }

        Material& material = materials[dc.material];
        u32 program = shaders[material.shader].handle;
        if (program != curProgram)
        {
            glUseProgram(program);
            curProgram = program;
        }
        if (dc.material != curMaterial || firstState)
        {
            const Material& m = materials[dc.material];

            if (!m.params.empty())
                glBindBufferRange(GL_UNIFORM_BUFFER, material_binding, materialBuffer, m.gpuOffset, m.params.size());

            for (u32 unit = 0; unit < m.textures.size(); ++unit)
            {
                const GpuTexture& t = textures[m.textures[unit]];
                glActiveTexture(GL_TEXTURE0 + unit);
                glBindTexture(t.target, t.handle);
            }

            curMaterial = dc.material;

            apply_state(m.state, curState, firstState);
            firstState = false;
        }

        const u32 vao = pools.at(mesh.fmt).vao;
        if (vao != curVao)
        {
            glBindVertexArray(vao);
            curVao = vao;
        }

        glBindBufferRange(GL_UNIFORM_BUFFER, object_binding, objectBuffer, GLintptr(i) * materialStride,
                          sizeof(ObjectData));

        if (dc.instanceBuffer != invalid_handle)
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, instance_binding, buffers[dc.instanceBuffer].handle);

        glDrawElementsInstancedBaseVertexBaseInstance(
            GL_TRIANGLES, GLsizei(mesh.idx), GL_UNSIGNED_INT,
            reinterpret_cast<const void*>(std::uintptr_t(mesh.first_idx) * sizeof(u32)), GLsizei(dc.instanceCount),
            GLint(mesh.base_vtx), 0);
    }

    glBindVertexArray(0);
    drawGpuScope.reset();
    drawScope.reset();

    if (mainBound && postActive)
    {
        prof::Scope postScope("post");
        prof::GpuScope postGpu("post");
        run_post(windowViewport);
    }
    else if (curTarget != invalid_handle)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(windowViewport[0], windowViewport[1], windowViewport[2], windowViewport[3]);
    }

    if (offscreenDepth == 0)
    {
        prof::Scope uiScope("ui");
        prof::GpuScope uiGpu("ui");
        profiler.count("main.ui_batches", double(uiBatches.size()));
        render_ui(windowViewport);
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
    if (!pendingScreenshot.empty())
    {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(windowViewport[0], windowViewport[1], windowViewport[2], windowViewport[3]);
        screenshot(pendingScreenshot);
        pendingScreenshot.clear();
    }

    if (video.recording())
    {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        video.capture();
    }

    frameFences.emplace_back(frameSerial, glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0));
    ++frameSerial;
    while (frameFences.size() > 8)
    {
        glDeleteSync(static_cast<GLsync>(frameFences.front().second));
        frameFences.erase(frameFences.begin());
    }

    drawCalls.clear();
    jointStaging.clear();
}

bool RenderMgr::frame_complete(std::uint64_t serial)
{
    if (serial >= frameSerial)
        return false;
    while (!frameFences.empty() && frameFences.front().first <= serial)
    {
        auto [s, sync] = frameFences.front();
        const GLenum state = glClientWaitSync(static_cast<GLsync>(sync), 0, 0);
        if (state != GL_ALREADY_SIGNALED && state != GL_CONDITION_SATISFIED)
            return false;
        glDeleteSync(static_cast<GLsync>(sync));
        frameFences.erase(frameFences.begin());
        if (s == serial)
            return true;
    }
    return true;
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
    if (((fmt & VertexFormat::UV2) == VertexFormat::UV2))
        throw std::runtime_error("UV2 isn't in Vertex yet");

    FormatPool pool;
    pool.vertexCap = initial_vertex_cap;
    pool.indexCap = initial_index_cap;
    pool.vbo = make_buffer(GLsizeiptr(pool.vertexCap) * sizeof(Vertex));
    pool.ibo = make_buffer(GLsizeiptr(pool.indexCap) * sizeof(u32));

    glGenVertexArrays(1, &pool.vao);
    glBindVertexArray(pool.vao);

    for (GLuint loc = 0; loc < std::size(attribs); ++loc)
    {
        const AttribInfo& a = attribs[loc];
        if (!((fmt & a.flag) == a.flag))
            continue;

        glEnableVertexAttribArray(loc);
        if (a.is_int)
            glVertexAttribIFormat(loc, a.components, GL_UNSIGNED_SHORT, a.offset);
        else
            glVertexAttribFormat(loc, a.components, GL_FLOAT, GL_FALSE, a.offset);
        glVertexAttribBinding(loc, 0);
    }

    glBindVertexBuffer(0, pool.vbo, 0, sizeof(Vertex));
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, pool.ibo);

    glBindVertexArray(0);

    return pools.emplace(fmt, pool).first->second;
}

void RenderMgr::upload_materials()
{
    double uploaded = 0.0;
    for (Material& m : materials)
    {
        if (!m.dirty || m.params.empty())
            continue;
        upload(materialBuffer, m.gpuOffset, GLsizeiptr(m.params.size()), m.params.data());
        m.dirty = false;
        uploaded += 1.0;
    }
    prof::Profiler::get().count("materials_uploaded", uploaded);
}
