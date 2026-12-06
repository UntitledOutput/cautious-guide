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
#include <vector>

using namespace graphics;
using namespace graphics::detail;

namespace
{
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
    const int hw = std::max(1, w / 2), hh = std::max(1, h / 2);
    for (RenderTargetHandle t : {hdrTarget, bloomA, bloomB, dofA, dofB})
        destroy_render_target(t);
    for (RenderTargetHandle t : radialTargets)
        destroy_render_target(t);
    radialTargets.clear();
    hdrTarget = create_render_target({w, h, {PixelFormat::RGBA16F}, PixelFormat::Depth32F, {0.1f, 0.1f, 0.12f, 1.0f}});
    bloomA = create_render_target({hw, hh, {PixelFormat::RGBA16F}, PixelFormat::None, {0, 0, 0, 0}});
    bloomB = create_render_target({hw, hh, {PixelFormat::RGBA16F}, PixelFormat::None, {0, 0, 0, 0}});
    dofA = create_render_target({hw, hh, {PixelFormat::RGBA16F}, PixelFormat::None, {0, 0, 0, 0}});
    dofB = create_render_target({hw, hh, {PixelFormat::RGBA16F}, PixelFormat::None, {0, 0, 0, 0}});
    const rhi::SamplerId linear = sampler(linear_clamp_sampler(false));
    for (RenderTargetHandle t : {hdrTarget, bloomA, bloomB, dofA, dofB})
        textures[targets[t].colors[0]].sampler = linear;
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

RenderTargetHandle RenderMgr::radial_target(float resolution)
{
    const float scale = std::clamp(resolution, 0.1f, 1.0f);
    const int w = std::max(1, int(float(postW) * scale)), h = std::max(1, int(float(postH) * scale));
    for (RenderTargetHandle t : radialTargets)
        if (targets[t].width == w && targets[t].height == h)
            return t;
    const RenderTargetHandle made =
        create_render_target({w, h, {PixelFormat::RGBA16F}, PixelFormat::None, {0, 0, 0, 0}});
    textures[targets[made].colors[0]].sampler = sampler(linear_clamp_sampler(false));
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

    const auto blur =
        [&](TextureHandle src, RenderTargetHandle tmp, RenderTargetHandle dst, int iterations, float spread)
    {
        const ShaderLayout& layout = shaders[postBlur].layout;
        TextureHandle in = src;
        for (int i = 0; i < iterations; ++i)
        {
            ParamBlock horizontal(layout);
            horizontal.set("uDirection", math::vec2{spread, 0.0f});
            draw(tmp, postBlur, horizontal, [&](const ShaderLayout& l) { bind_named_texture(l, "uSource", in); });
            ParamBlock vertical(layout);
            vertical.set("uDirection", math::vec2{0.0f, spread});
            const TextureHandle mid = targets[tmp].colors[0];
            draw(dst, postBlur, vertical, [&](const ShaderLayout& l) { bind_named_texture(l, "uSource", mid); });
            in = targets[dst].colors[0];
        }
    };

    const TextureHandle sceneTex = targets[hdrTarget].colors[0];
    const auto soften_and_overlay = [&]
    {
        if (post_.dof)
            blur(sceneTex, dofA, dofB, 2, 1.0f);

        if (!postDraws.empty())
        {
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
                std::memcpy(block.data(), d.params.data(),
                            std::min(block.size(), d.params.size() * sizeof(math::vec4)));
                bind_params(s.layout, block);
                bind_named_samplers(s.layout);
                bind_named_texture(s.layout, "uTexture", d.texture);
                bind_named_texture(s.layout, "uDepth", targets[hdrTarget].depth);
                cmd.draw(d.vertexCount, 1, 0);
            }
            end_pass();
        }
    };

    const math::vec4 vignetteShape{post_.vignetteRange.x, post_.vignetteRange.y, post_.vignetteScale.x,
                                   post_.vignetteScale.y};
    const math::vec4 vignetteOffset{post_.vignetteOffset.x, post_.vignetteOffset.y,
                                    post_.vignette && post_.dof ? post_.vignetteBlur : 0.0f, 0.0f};
    const bool radial = offscreenDepth == 0 && !radialBlurs.empty() && postDof != invalid_handle &&
                        postRadialBlur != invalid_handle && postRadialDisc != invalid_handle;
    if (radial)
    {
        soften_and_overlay();
        if (post_.dof)
        {
            ParamBlock p(shaders[postDof].layout);
            p.set("uFocus", math::vec4{post_.dofStart, post_.dofEnd, post_.dofLevel, 0.0f});
            p.set("uVignetteShape", vignetteShape);
            p.set("uVignetteOffset", vignetteOffset);
            draw_with(post_blend_state(BlendMode::Alpha), postOverlay, postDof, p,
                      [&](const ShaderLayout& l)
                      {
                          bind_named_texture(l, "uSource", targets[dofB].colors[0]);
                          bind_named_texture(l, "uDepth", targets[hdrTarget].depth);
                      });
        }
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

    const bool doBloom = post_.bloom && post_.bloomIntensity > 0.0f;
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

    if (doBloom)
    {
        ParamBlock p(shaders[postBright].layout);
        p.set("uThreshold", post_.bloomThreshold);
        p.set("uBalance",
              math::vec4{post_.bloomBalance.x, post_.bloomBalance.y, post_.bloomBalance.z, post_.bloomLuminance});
        draw(bloomA, postBright, p,
             [&](const ShaderLayout& l)
             {
                 bind_named_texture(l, "uSource", sceneTex);
                 bind_named_texture(l, "uExposure", exposureTex);
             });
        blur(targets[bloomA].colors[0], bloomB, bloomA, std::max(1, post_.bloomIterations),
             std::max(post_.bloomExpand, 0.01f));
    }
    if (!radial)
        soften_and_overlay();

    const bool composeDof = post_.dof && !radial;
    ParamBlock p(shaders[postComposite].layout);
    p.set("uPost",
          math::vec4{doBloom ? post_.bloomIntensity : 0.0f, composeDof ? 1.0f : 0.0f, post_.dofStart, post_.dofEnd});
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
             bind_named_texture(l, "uBloom", targets[bloomA].colors[0]);
             bind_named_texture(l, "uDof", targets[dofB].colors[0]);
             bind_named_texture(l, "uDepth", targets[hdrTarget].depth);
             bind_named_texture(l, "ccLut", lutTex);
             bind_named_texture(l, "uExposure", exposureTex);
         });
}
