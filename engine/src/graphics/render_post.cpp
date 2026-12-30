#include "core/profiler.hpp"
#include "graphics/render.hpp"
#include "graphics/render_internal.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace graphics;
using namespace graphics::detail;

namespace
{
    constexpr int star_picture_height = 720;

    class ParamBlock
    {
    public:
        explicit ParamBlock(const ShaderLayout& l) : layout(l), data(l.blockSize, 0) {}

        template <typename T>
        void set(std::string_view name, const T& value)
        {
            const auto it = layout.params.find(name);
            if (it == layout.params.end() || sizeof(T) > it->second.size)
                return;
            std::memcpy(data.data() + it->second.offset, &value, sizeof(T));
        }

        std::span<const byte> bytes() const { return data; }

    private:
        const ShaderLayout& layout;
        std::vector<byte> data;
    };

    constexpr int max_radial_samples = 64;

    constexpr RenderState post_state{.blend = false, .depthWrite = false, .cullBack = false};
    constexpr RenderState post_additive_state{
        .blend = true, .depthWrite = false, .cullBack = false, .additive = true};

    constexpr RenderState post_blend_state(BlendMode mode)
    {
        return {.blend = true, .depthWrite = false, .cullBack = false, .blendMode = mode};
    }
}

void RenderMgr::copy_scene_color(RenderTargetHandle source)
{
    end_pass();
    const GpuTexture& src = textures[targets[source].colors[0]];
    if (src.width != sceneColorW || src.height != sceneColorH || src.format != sceneColorFormat)
    {
        rhi::TextureDesc d;
        d.format = src.format;
        d.width = u32(src.width);
        d.height = u32(src.height);
        d.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
        replace_texture(sceneColorTexture, d, linear_clamp_sampler(false));
        sceneColorW = src.width;
        sceneColorH = src.height;
        sceneColorFormat = src.format;
    }
    rhi::TextureRegion from, to;
    from.texture = src.id;
    to.texture = textures[sceneColorTexture].id;
    device->commands().copy_texture(from, to);
}

void RenderMgr::copy_scene_depth(RenderTargetHandle source)
{
    if (targets[source].depth == invalid_handle)
        return;
    end_pass();
    const GpuTexture& src = textures[targets[source].depth];
    if (src.width != sceneDepthW || src.height != sceneDepthH || src.format != sceneDepthFormat)
    {
        rhi::TextureDesc d;
        d.format = src.format;
        d.width = u32(src.width);
        d.height = u32(src.height);
        d.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
        replace_texture(sceneDepthTexture, d, attachment_sampler());
        sceneDepthW = src.width;
        sceneDepthH = src.height;
        sceneDepthFormat = src.format;
    }
    rhi::TextureRegion from, to;
    from.texture = src.id;
    to.texture = textures[sceneDepthTexture].id;
    device->commands().copy_texture(from, to);
}

TextureHandle RenderMgr::capture_ui_backdrop(const FrameData& fd)
{
    end_pass();
    const int w = std::max(1, backbufferW / 2), h = std::max(1, backbufferH / 2);
    if (backdropA == invalid_handle || w != backdropW || h != backdropH)
    {
        for (RenderTargetHandle t : {backdropA, backdropB})
            if (t != invalid_handle)
                destroy_render_target(t);
        backdropA = create_render_target({w, h, {PixelFormat::RGBA16F}, PixelFormat::None, {0, 0, 0, 0}});
        backdropB = create_render_target({w, h, {PixelFormat::RGBA16F}, PixelFormat::None, {0, 0, 0, 0}});
        const rhi::SamplerId linear = sampler(linear_clamp_sampler(false));
        for (RenderTargetHandle t : {backdropA, backdropB})
            textures[targets[t].colors[0]].sampler = linear;
        backdropW = w;
        backdropH = h;
    }
    rhi::CommandBuffer& cmd = device->commands();
    rhi::TextureRegion from, to;
    from.texture = textures[targets[backbuffer].colors[0]].id;
    to.texture = textures[targets[backdropA].colors[0]].id;
    cmd.blit_texture(from, to, rhi::Filter::Linear);
    if (postBlur == invalid_handle)
        return targets[backdropA].colors[0];
    const GpuShader& s = shaders[postBlur];
    const auto pass = [&](RenderTargetHandle target, TextureHandle source, math::vec2 direction)
    {
        begin_pass(target, rhi::LoadOp::DontCare);
        const rhi::PipelineId pso =
            pipeline(key_for(postBlur, LayoutKind::Empty, VertexFormat::None, post_state, false));
        if (!pso)
        {
            end_pass();
            return;
        }
        cmd.set_pipeline(pso);
        bind_frame(s.layout, fd);
        ParamBlock params(s.layout);
        params.set("uDirection", direction);
        bind_params(s.layout, params.bytes());
        bind_named_samplers(s.layout);
        bind_named_texture(s.layout, "uSource", source);
        cmd.draw(3, 1, 0);
        end_pass();
    };
    pass(backdropB, targets[backdropA].colors[0], {1.0f, 0.0f});
    pass(backdropA, targets[backdropB].colors[0], {0.0f, 1.0f});
    return targets[backdropA].colors[0];
}

void RenderMgr::remap_cubemap(TextureHandle source, TextureHandle cube, ShaderHandle shader, const math::vec4& params)
{
    if (!texture_alive(source) || !texture_alive(cube) || shader == invalid_handle)
        return;
    end_pass();
    const int size = textures[cube].size;
    const GpuShader& s = shaders[shader];
    const rhi::PipelineId pso = pipeline(key_for(shader, LayoutKind::Empty, VertexFormat::None, post_state, false));
    if (!pso)
        return;
    if (cubeRemapTarget == invalid_handle || targets[cubeRemapTarget].width != size)
    {
        destroy_render_target(cubeRemapTarget);
        cubeRemapTarget = create_render_target({size, size, {PixelFormat::RGBA16F}, PixelFormat::None, {0, 0, 0, 0}});
    }
    rhi::CommandBuffer& cmd = device->commands();
    for (int face = 0; face < 6; ++face)
    {
        begin_pass(cubeRemapTarget, rhi::LoadOp::DontCare);
        cmd.set_pipeline(pso);
        ParamBlock block(s.layout);
        block.set("uParams", params);
        block.set("uFace", face);
        bind_params(s.layout, block.bytes());
        bind_named_samplers(s.layout);
        bind_named_texture(s.layout, "uSource", source);
        cmd.draw(3, 1, 0);
        end_pass();

        rhi::TextureRegion from, to;
        from.texture = textures[targets[cubeRemapTarget].colors[0]].id;
        to.texture = textures[cube].id;
        to.slice = u32(face);
        from.width = to.width = u32(size);
        from.height = to.height = u32(size);
        cmd.copy_texture(from, to);
    }
    cmd.generate_mipmaps(textures[cube].id);
}

void RenderMgr::blur_cubemap_mips(TextureHandle cube, ShaderHandle shader)
{
    if (!texture_alive(cube) || shader == invalid_handle)
        return;
    end_pass();
    const int size = textures[cube].size;
    const int levels = 1 + int(std::floor(std::log2(float(size))));
    if (levels < 2)
        return;
    prof::Scope blurScope("cube_blur");
    prof::GpuScope blurGpu("cube_blur");
    const GpuShader& s = shaders[shader];
    const TextureHandle scratch = create_cubemap(size / 2);
    rhi::CommandBuffer& cmd = device->commands();
    for (int level = 1; level < levels; ++level)
    {
        const int width = size >> level;
        const RenderTargetHandle target =
            create_render_target({width, width, {PixelFormat::RGBA16F}, PixelFormat::None, {0, 0, 0, 0}});
        const auto pass = [&](TextureHandle source, int sourceWidth, math::vec2 direction, TextureHandle dest, int mip)
        {
            for (int face = 0; face < 6; ++face)
            {
                begin_pass(target, rhi::LoadOp::DontCare);
                const rhi::PipelineId pso =
                    pipeline(key_for(shader, LayoutKind::Empty, VertexFormat::None, post_state, false));
                if (pso)
                {
                    cmd.set_pipeline(pso);
                    ParamBlock block(s.layout);
                    block.set("uParams", math::vec4{float(sourceWidth), float(level - 1), direction.x, direction.y});
                    block.set("uFace", face);
                    bind_params(s.layout, block.bytes());
                    bind_named_samplers(s.layout);
                    bind_named_texture(s.layout, "uSource", source);
                    cmd.draw(3, 1, 0);
                }
                end_pass();

                rhi::TextureRegion from, to;
                from.texture = textures[targets[target].colors[0]].id;
                to.texture = textures[dest].id;
                to.slice = u32(face);
                to.mip = u32(mip);
                from.width = to.width = u32(width);
                from.height = to.height = u32(width);
                cmd.copy_texture(from, to);
            }
        };
        pass(cube, width * 2, {1.0f, 0.0f}, scratch, level - 1);
        pass(scratch, width, {0.0f, 1.0f}, cube, level);
        destroy_render_target(target);
    }
    destroy_texture(scratch);
}

void RenderMgr::filter_texture(TextureHandle source, RenderTargetHandle target, ShaderHandle shader,
                               const math::vec4& params)
{
    if (!texture_alive(source) || target >= targets.size() || shader == invalid_handle)
        return;
    begin_pass(target, rhi::LoadOp::DontCare);
    const GpuShader& s = shaders[shader];
    const rhi::PipelineId pso = pipeline(key_for(shader, LayoutKind::Empty, VertexFormat::None, post_state, false));
    if (pso)
    {
        rhi::CommandBuffer& cmd = device->commands();
        cmd.set_pipeline(pso);
        ParamBlock block(s.layout);
        block.set("uParams", params);
        bind_params(s.layout, block.bytes());
        bind_named_samplers(s.layout);
        bind_named_texture(s.layout, "uSource", source);
        cmd.draw(3, 1, 0);
    }
    end_pass();
}

void RenderMgr::set_post_shaders(ShaderHandle bright, ShaderHandle blur, ShaderHandle composite)
{
    postBright = bright;
    postBlur = blur;
    postComposite = composite;
}

void RenderMgr::ensure_post_targets(int w, int h)
{
    if (hdrTarget != invalid_handle && w == postW && h == postH)
        return;
    for (RenderTargetHandle t : {hdrTarget, bloomMask})
        destroy_render_target(t);
    destroy_dof_halves();
    for (BlurPair& level : bloomLevels)
        destroy_blur_pair(level);
    for (BlurPair& round : bloomStreakTargets)
        destroy_blur_pair(round);
    bloomStreakTargets.clear();
    bloomStreakKind = BloomStreaks::None;
    ensure_star_targets(0);
    for (RenderTargetHandle t : radialTargets)
        destroy_render_target(t);
    radialTargets.clear();
    hdrTarget = create_render_target({w, h, {PixelFormat::RGBA16F}, PixelFormat::Depth32F, {0.1f, 0.1f, 0.12f, 1.0f}});
    textures[targets[hdrTarget].colors[0]].sampler = sampler(linear_clamp_sampler(false));
    bloomMask = create_blur_target(w / 4, h / 4);
    int levelW = w / 4, levelH = h / 4;
    for (BlurPair& level : bloomLevels)
    {
        levelW /= 2;
        levelH /= 2;
        level = {create_blur_target(levelW, levelH), create_blur_target(levelW, levelH)};
    }
    if (postOverlay == invalid_handle)
    {
        targets.emplace_back();
        postOverlay = RenderTargetHandle(targets.size() - 1);
    }
    GpuRenderTarget& overlay = targets[postOverlay];
    overlay.alive = true;
    overlay.width = w;
    overlay.height = h;
    overlay.colors = {targets[hdrTarget].colors[0]};
    if (lum64 == invalid_handle)
    {
        lum64 = create_render_target({64, 64, {PixelFormat::RGBA16F}, PixelFormat::None, {0, 0, 0, 0}});
        lum16 = create_render_target({16, 16, {PixelFormat::RGBA16F}, PixelFormat::None, {0, 0, 0, 0}});
        lum4 = create_render_target({4, 4, {PixelFormat::RGBA16F}, PixelFormat::None, {0, 0, 0, 0}});
        lum1 = create_render_target({1, 1, {PixelFormat::RGBA16F}, PixelFormat::None, {0, 0, 0, 0}});
        expA = create_render_target({1, 1, {PixelFormat::RGBA32F}, PixelFormat::None, {0, 0, 0, 0}});
        expB = create_render_target({1, 1, {PixelFormat::RGBA32F}, PixelFormat::None, {0, 0, 0, 0}});
        expReset = true;
    }
    postW = w;
    postH = h;
    prepare_radial_pipelines();
}

void RenderMgr::ensure_late_target()
{
    if (lateTarget == invalid_handle)
    {
        targets.emplace_back();
        lateTarget = RenderTargetHandle(targets.size() - 1);
    }

    // finished colour with the scene's depth
    GpuRenderTarget& late = targets[lateTarget];
    late.alive = true;
    late.width = backbufferW;
    late.height = backbufferH;
    late.colors = {targets[backbuffer].colors[0]};
    late.depth = targets[hdrTarget].depth;
}

RenderTargetHandle RenderMgr::create_blur_target(int w, int h)
{
    const RenderTargetHandle made = create_render_target(
        {std::max(1, w), std::max(1, h), {PixelFormat::RGBA16F}, PixelFormat::None, {0, 0, 0, 0}});
    textures[targets[made].colors[0]].sampler = sampler(linear_clamp_sampler(false));
    return made;
}

void RenderMgr::destroy_blur_pair(BlurPair& pair)
{
    destroy_render_target(pair.result);
    destroy_render_target(pair.scratch);
    pair = {};
}

void RenderMgr::destroy_dof_halves()
{
    for (RenderTargetHandle t : dofHalves)
        destroy_render_target(t);
    dofHalves.clear();
    if (dofPicture != invalid_handle)
        destroy_texture(dofPicture);
    dofPicture = invalid_handle;
}

void RenderMgr::ensure_dof_halves()
{
    int w = std::max(1, postW / 2), h = std::max(1, postH / 2);
    const int most = 1 + int(std::floor(std::log2(float(std::max(w, h)))));
    const int count = std::clamp(int(std::ceil(post_.dofLevel)), 1, most);
    if (int(dofHalves.size()) == count)
        return;
    destroy_dof_halves();
    rhi::TextureDesc d;
    d.format = PixelFormat::RGBA16F;
    d.width = u32(w);
    d.height = u32(h);
    d.mipLevels = u32(count);
    d.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    dofPicture = make_texture(d, linear_clamp_sampler(true));
    for (int i = 0; i < count; ++i)
    {
        dofHalves.push_back(create_blur_target(w, h));
        w = std::max(1, w / 2);
        h = std::max(1, h / 2);
    }
}

void RenderMgr::copy_captured_frame()
{
    if (frameCapture == invalid_handle)
        return;
    end_pass();
    rhi::TextureRegion from, to;
    from.texture = textures[targets[backbuffer].colors[0]].id;
    to.texture = textures[targets[frameCapture].colors[0]].id;
    device->commands().blit_texture(from, to, rhi::Filter::Linear);
    frameCapture = invalid_handle;
}

void RenderMgr::ensure_bloom_streaks()
{
    if (bloomStreakKind == post_.bloom.streaks && bloomStreakCount == post_.bloom.streakRounds)
        return;
    for (BlurPair& round : bloomStreakTargets)
        destroy_blur_pair(round);
    bloomStreakTargets.clear();
    bloomStreakKind = post_.bloom.streaks;
    bloomStreakCount = post_.bloom.streakRounds;
    if (bloomStreakKind == BloomStreaks::None)
        return;
    const bool sideways = bloomStreakKind == BloomStreaks::Sideways;
    int w = targets[bloomMask].width, h = targets[bloomMask].height;
    for (int i = 0; i < bloomStreakCount; ++i)
    {
        int& side = sideways ? w : h;
        side /= 2;
        if (side < 1)
            break;
        bloomStreakTargets.push_back({create_blur_target(w, h), create_blur_target(w, h)});
    }
}

void RenderMgr::ensure_star_targets(int halvings)
{
    if (starHalvings == halvings)
        return;
    destroy_blur_pair(starTargets);
    starHalvings = halvings;
    if (halvings == 0)
        return;
    const int h = star_picture_height >> halvings, w = std::max(1, h * postW / std::max(1, postH));
    starTargets = {create_blur_target(w, h), create_blur_target(w, h)};
}

RenderTargetHandle RenderMgr::radial_target(float resolution)
{
    const float scale = std::clamp(resolution, 0.1f, 1.0f);
    const int w = std::max(1, int(float(postW) * scale)), h = std::max(1, int(float(postH) * scale));
    for (RenderTargetHandle t : radialTargets)
        if (targets[t].width == w && targets[t].height == h)
            return t;
    const RenderTargetHandle made = create_blur_target(w, h);
    radialTargets.push_back(made);
    return made;
}

void RenderMgr::prepare_radial_pipelines()
{
    if (postDof == invalid_handle || postRadialBlur == invalid_handle || postRadialDisc == invalid_handle)
        return;
    const PassFormats saved = passFormats;
    passFormats = {};
    passFormats.colorCount = 1;
    passFormats.colors[0] = PixelFormat::RGBA16F;
    const auto prepare = [&](ShaderHandle shader, const RenderState& state)
    { pipeline(key_for(shader, LayoutKind::Empty, VertexFormat::None, state, false)); };
    prepare(postDof, post_blend_state(BlendMode::Alpha));
    prepare(postRadialBlur, post_state);
    prepare(postRadialDisc, post_blend_state(BlendMode::Alpha));
    passFormats = saved;
}

void RenderMgr::run_post(const FrameData& fd)
{
    rhi::CommandBuffer& cmd = device->commands();

    const auto draw_with = [&](const RenderState& state, RenderTargetHandle target, ShaderHandle shader,
                               const ParamBlock& params, const auto& bindTextures)
    {
        begin_pass(target, state.blend ? rhi::LoadOp::Load : rhi::LoadOp::DontCare);
        const GpuShader& s = shaders[shader];
        const rhi::PipelineId pso = pipeline(key_for(shader, LayoutKind::Empty, VertexFormat::None, state, false));
        if (pso)
        {
            cmd.set_pipeline(pso);
            bind_frame(s.layout, fd);
            bind_params(s.layout, params.bytes());
            bind_named_samplers(s.layout);
            bindTextures(s.layout);
            cmd.draw(3, 1, 0);
        }
        end_pass();
    };
    const auto draw = [&](RenderTargetHandle target, ShaderHandle shader, const ParamBlock& params,
                          const auto& bindTextures) { draw_with(post_state, target, shader, params, bindTextures); };

    const TextureHandle sceneTex = targets[hdrTarget].colors[0];
    const math::vec4 vignetteShape{post_.vignetteRange.x, post_.vignetteRange.y, post_.vignetteScale.x,
                                   post_.vignetteScale.y};
    bool dofPending = post_.dof && postDofHalf != invalid_handle && postDof != invalid_handle;
    const math::vec4 vignetteOffset{post_.vignetteOffset.x, post_.vignetteOffset.y,
                                    post_.vignette && dofPending ? post_.vignetteBlur : 0.0f, 0.0f};
    const math::vec4 focus{post_.dofStart, post_.dofEnd, post_.dofLevel, 0.0f};
    const auto mix_dof = [&]
    {
        if (!dofPending)
            return;
        ParamBlock p(shaders[postDof].layout);
        p.set("uFocus", focus);
        p.set("uVignetteShape", vignetteShape);
        p.set("uVignetteOffset", vignetteOffset);
        draw_with(post_blend_state(BlendMode::Alpha), postOverlay, postDof, p,
                  [&](const ShaderLayout& l)
                  {
                      bind_named_texture(l, "uSource", dofPicture);
                      bind_named_texture(l, "uDepth", targets[hdrTarget].depth);
                  });
        dofPending = false;
    };
    if (dofPending)
    {
        ensure_dof_halves();
        TextureHandle above = sceneTex;
        for (size_t i = 0; i < dofHalves.size(); ++i)
        {
            const RenderTargetHandle half = dofHalves[i];
            const math::vec2 size{float(targets[half].width), float(targets[half].height)};
            ParamBlock p(shaders[postDofHalf].layout);
            p.set("uSize", size);
            draw(half, postDofHalf, p, [&](const ShaderLayout& l) { bind_named_texture(l, "uSource", above); });
            above = targets[half].colors[0];
            rhi::TextureRegion from, to;
            from.texture = textures[above].id;
            to.texture = textures[dofPicture].id;
            to.mip = u32(i);
            from.width = to.width = u32(targets[half].width);
            from.height = to.height = u32(targets[half].height);
            cmd.copy_texture(from, to);
        }
    }
    const TextureHandle softTex = dofPending ? dofPicture : sceneTex;

    const bool radial = offscreenDepth == 0 && !radialBlurs.empty() && postDof != invalid_handle &&
                        postRadialBlur != invalid_handle && postRadialDisc != invalid_handle;
    if (radial)
    {
        mix_dof();
        for (const RadialBlur& r : radialBlurs)
        {
            const math::vec2 center{r.center.x * 0.5f + 0.5f, r.center.y * 0.5f + 0.5f};
            const RenderTargetHandle blurred = radial_target(r.resolution);
            ParamBlock streaks(shaders[postRadialBlur].layout);
            streaks.set("uCenter", center);
            streaks.set("uStrength", r.strength);
            streaks.set("uSamples", std::clamp(r.samples, 1, max_radial_samples));
            draw(blurred, postRadialBlur, streaks,
                 [&](const ShaderLayout& l) { bind_named_texture(l, "uSource", sceneTex); });
            ParamBlock disc(shaders[postRadialDisc].layout);
            disc.set("uDisc", math::vec4{center.x, center.y, std::max(r.radius.x * 0.5f, 1e-5f),
                                         std::max(r.radius.y * 0.5f, 1e-5f)});
            disc.set("uColor", r.color);
            disc.set("uRings", r.rings);
            draw_with(post_blend_state(r.blend), postOverlay, postRadialDisc, disc,
                      [&](const ShaderLayout& l)
                      { bind_named_texture(l, "uSource", targets[blurred].colors[0]); });
        }
    }

    const bool doBloom = post_.bloom.enabled && post_.bloom.intensity > 0.0f && postBloomBlur != invalid_handle &&
                         postBloomMix != invalid_handle;
    TextureHandle exposureTex = whiteTexture;
    if (postLum != invalid_handle && postAdapt != invalid_handle)
    {
        const auto now = std::chrono::steady_clock::now();
        float dt =
            lastPostTime.time_since_epoch().count() ? std::chrono::duration<float>(now - lastPostTime).count() : 0.0f;
        lastPostTime = now;
        dt = std::clamp(dt, 0.0f, 0.25f);

        TextureHandle src = sceneTex;
        int first = 1;
        for (RenderTargetHandle t : {lum64, lum16, lum4, lum1})
        {
            ParamBlock p(shaders[postLum].layout);
            p.set("uFirst", first);
            p.set("uDstSize", math::vec2{float(targets[t].width), float(targets[t].height)});
            p.set("uMeter", math::vec4{post_.exposureMeterOffset.x, post_.exposureMeterOffset.y,
                                       post_.exposureMeterScale.x, post_.exposureMeterScale.y});
            draw(t, postLum, p, [&](const ShaderLayout& l) { bind_named_texture(l, "uSource", src); });
            src = targets[t].colors[0];
            first = 0;
        }

        const RenderTargetHandle prev = expFlip ? expB : expA;
        const RenderTargetHandle next = expFlip ? expA : expB;
        expFlip = !expFlip;
        ParamBlock p(shaders[postAdapt].layout);
        p.set("uParams", math::vec4{post_.exposureMid, post_.exposureBlendUp, post_.exposureBlendDown, dt * 60.0f});
        p.set("uRange", math::vec2{post_.exposureMin, post_.exposureMax});
        p.set("uFixed", post_.autoExposure ? 0.0f : post_.exposure);
        p.set("uReset", expReset ? 1.0f : 0.0f);
        expReset = false;
        draw(next, postAdapt, p,
             [&](const ShaderLayout& l)
             {
                 bind_named_texture(l, "uAvg", targets[lum1].colors[0]);
                 bind_named_texture(l, "uPrev", targets[prev].colors[0]);
             });
        exposureTex = targets[next].colors[0];
    }

    const auto mix = [&](const RenderState& state, RenderTargetHandle to, RenderTargetHandle wide,
                         const math::vec3& wideColor, RenderTargetHandle narrow, const math::vec3& narrowColor)
    {
        ParamBlock p(shaders[postBloomMix].layout);
        p.set("uWideColor", math::vec4{wideColor.x, wideColor.y, wideColor.z, 0.0f});
        p.set("uNarrowColor", math::vec4{narrowColor.x, narrowColor.y, narrowColor.z, 0.0f});
        draw_with(state, to, postBloomMix, p,
                  [&](const ShaderLayout& l)
                  {
                      bind_named_texture(l, "uWide", targets[wide].colors[0]);
                      bind_named_texture(l, "uNarrow", targets[narrow].colors[0]);
                  });
    };

    TextureHandle bloomTex = whiteTexture;
    if (doBloom)
    {
        const auto mask = [&](const DistanceRamp& fade, const DistanceRamp& glow, float intensity)
        {
            ParamBlock p(shaders[postBright].layout);
            p.set("uBalance", post_.bloom.balance);
            p.set("uBright", math::vec4{post_.bloom.threshold, post_.bloom.range, intensity, 0.0f});
            p.set("uFade", math::vec4{fade.start, fade.end, fade.from, fade.to});
            p.set("uGlow", math::vec4{glow.start, glow.end, glow.to, 0.0f});
            p.set("uFocus", math::vec4{focus.x, focus.y, focus.z, dofPending ? 1.0f : 0.0f});
            p.set("uVignetteShape", vignetteShape);
            p.set("uVignetteOffset", vignetteOffset);
            draw(bloomMask, postBright, p,
                 [&](const ShaderLayout& l)
                 {
                     bind_named_texture(l, "uSource", sceneTex);
                     bind_named_texture(l, "uSoft", softTex);
                     bind_named_texture(l, "uDepth", targets[hdrTarget].depth);
                 });
        };
        const auto shrink = [&](RenderTargetHandle from, RenderTargetHandle to)
        {
            rhi::TextureRegion src, dst;
            src.texture = textures[targets[from].colors[0]].id;
            dst.texture = textures[targets[to].colors[0]].id;
            cmd.blit_texture(src, dst, rhi::Filter::Linear);
        };
        const auto smooth = [&](RenderTargetHandle from, RenderTargetHandle to, math::vec2 direction)
        {
            ParamBlock p(shaders[postBloomBlur].layout);
            p.set("uDirection", direction);
            draw(to, postBloomBlur, p,
                 [&](const ShaderLayout& l) { bind_named_texture(l, "uSource", targets[from].colors[0]); });
        };
        mask({}, post_.bloom.distance, post_.bloom.intensity);
        RenderTargetHandle above = bloomMask;
        for (const BlurPair& level : bloomLevels)
        {
            shrink(above, level.result);
            smooth(level.result, level.scratch, {1.0f, 0.0f});
            smooth(level.scratch, level.result, {0.0f, 1.0f});
            above = level.result;
        }
        const auto& colors = post_.bloom.colors;
        const math::vec3& gather = post_.bloom.gather;
        const auto& levels = bloomLevels;
        mix(post_state, levels[2].scratch, levels[3].result, colors[3], levels[2].result, colors[2]);
        mix(post_state, levels[1].scratch, levels[2].scratch, colors[2], levels[1].result, colors[1]);
        mix(post_state, levels[0].scratch, levels[1].scratch, gather, levels[0].result, gather * colors[0]);

        ensure_bloom_streaks();
        if (!bloomStreakTargets.empty())
        {
            mask(post_.bloom.streakDistance, {.from = 0.0f, .to = 0.0f}, post_.bloom.streakIntensity);
            const math::vec2 direction =
                bloomStreakKind == BloomStreaks::Sideways ? math::vec2{1.0f, 0.0f} : math::vec2{0.0f, 1.0f};
            above = bloomMask;
            for (const BlurPair& round : bloomStreakTargets)
            {
                shrink(above, round.scratch);
                smooth(round.scratch, round.result, direction);
                above = round.result;
            }
            mix(post_additive_state, levels[0].scratch, above, post_.bloom.streakColor, above, math::vec3{});
        }
        bloomTex = targets[levels[0].scratch].colors[0];
    }

    if (!postDraws.empty())
    {
        if (postDof != invalid_handle)
            mix_dof();
        begin_pass(postOverlay, rhi::LoadOp::Load);
        for (const PostDraw& d : postDraws)
        {
            const GpuShader& s = shaders[d.shader];
            const rhi::PipelineId pso =
                pipeline(key_for(d.shader, LayoutKind::Empty, VertexFormat::None, post_additive_state, false));
            if (!pso)
                continue;
            cmd.set_pipeline(pso);
            bind_frame(s.layout, fd);
            std::vector<byte> block(s.layout.blockSize, 0);
            std::memcpy(block.data(), d.params.data(), std::min(block.size(), d.params.size() * sizeof(math::vec4)));
            bind_params(s.layout, block);
            bind_named_samplers(s.layout);
            bind_named_texture(s.layout, "uTexture", d.texture);
            bind_named_texture(s.layout, "uDepth", targets[hdrTarget].depth);
            cmd.draw(d.vertexCount, 1, 0);
        }
        end_pass();
    }

    const StarSettings& stars = post_.stars;
    const bool doStars = stars.enabled && stars.intensity > 0.0f && postStarMask != invalid_handle &&
                         postStarSmooth != invalid_handle && postStarBlur != invalid_handle &&
                         postBloomMix != invalid_handle;
    ensure_star_targets(doStars ? std::clamp(stars.halvings, 1, 8) : 0);
    if (doStars)
    {
        mix_dof();
        BlurPair& pair = starTargets;
        const auto redraw = [&](ShaderHandle shader, const ParamBlock& params)
        {
            draw(pair.scratch, shader, params,
                 [&](const ShaderLayout& l)
                 {
                     bind_named_texture(l, "uSource", targets[pair.result].colors[0]);
                 });
            std::swap(pair.result, pair.scratch);
        };
        const auto smooth = [&](int times)
        {
            for (int i = 0; i < times * 2; ++i)
            {
                ParamBlock p(shaders[postStarSmooth].layout);
                p.set("uDirection", i % 2 == 0 ? math::vec2{1.0f, 0.0f} : math::vec2{0.0f, 1.0f});
                redraw(postStarSmooth, p);
            }
        };

        ParamBlock mask(shaders[postStarMask].layout);
        mask.set("uThreshold", stars.threshold);
        draw(pair.result, postStarMask, mask,
             [&](const ShaderLayout& l) { bind_named_texture(l, "uSource", sceneTex); });
        smooth(stars.maskSmooths);
        const float first = math::radians(stars.angles.x), second = math::radians(-stars.angles.y);
        for (int i = 0; i < stars.passes; ++i)
        {
            const float reach = 2.0f * std::pow(stars.spread, float(i));
            const float h = i == 0 ? star_picture_height * 0.5f : float(targets[pair.result].height);
            const float w = h * float(postW) / float(postH);
            ParamBlock p(shaders[postStarBlur].layout);
            p.set("uSteps", math::vec4{std::cos(first) * reach / w, std::sin(first) * reach / h,
                                       std::cos(second) * reach / w, std::sin(second) * reach / h});
            p.set("uIntensity", stars.intensity);
            redraw(postStarBlur, p);
        }
        smooth(stars.smooths);
        mix(post_additive_state, postOverlay, pair.result, {1.0f, 1.0f, 1.0f}, pair.result, {});
    }

    ParamBlock p(shaders[postComposite].layout);
    p.set("uPost", math::vec4{doBloom ? 1.0f : 0.0f, dofPending ? 1.0f : 0.0f, post_.dofStart, post_.dofEnd});
    p.set("uDofLevel", post_.dofLevel);
    const math::vec4& vc = post_.vignetteColor;
    p.set("uVignetteColor", math::vec4{vc.x, vc.y, vc.z, post_.vignette ? vc.w : 0.0f});
    p.set("uVignetteShape", vignetteShape);
    p.set("uVignetteOffset", vignetteOffset);
    const auto lut = globalTextures.find("ccLut");
    const TextureHandle lutTex = lut != globalTextures.end() ? lut->second : whiteTexture;
    draw(backbuffer, postComposite, p,
         [&](const ShaderLayout& l)
         {
             bind_named_texture(l, "uScene", sceneTex);
             bind_named_texture(l, "uBloom", bloomTex);
             bind_named_texture(l, "uDof", softTex);
             bind_named_texture(l, "uDepth", targets[hdrTarget].depth);
             bind_named_texture(l, "ccLut", lutTex);
             bind_named_texture(l, "uExposure", exposureTex);
         });
}
