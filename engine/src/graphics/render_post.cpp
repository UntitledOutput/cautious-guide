#include "graphics/gl_internal.hpp"
#include "graphics/render.hpp"

#include <glad/glad.h>

#include <algorithm>
#include <chrono>
#include <cmath>

using namespace graphics;
using namespace graphics::gl;

void RenderMgr::copy_scene_color(int x, int y, int w, int h, u32 internalFormat)
{
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, textures[sceneColorTexture].handle);
    if (w != sceneColorW || h != sceneColorH || internalFormat != sceneColorFormat)
    {
        glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, w, h, 0, GL_RGBA,
                     internalFormat == GL_RGBA16F ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        sceneColorW = w;
        sceneColorH = h;
        sceneColorFormat = internalFormat;
    }
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x, y, w, h);
}

void RenderMgr::set_post_shaders(ShaderHandle bright, ShaderHandle blur, ShaderHandle composite)
{
    postBright = bright;
    postBlur = blur;
    postComposite = composite;
    if (!postVao)
        glGenVertexArrays(1, &postVao);
}

void RenderMgr::ensure_post_targets(int w, int h)
{
    if (hdrTarget != invalid_handle && w == postW && h == postH)
        return;
    const int hw = std::max(1, w / 2), hh = std::max(1, h / 2);
    for (RenderTargetHandle t : {hdrTarget, bloomA, bloomB, dofA, dofB})
        destroy_render_target(t);
    hdrTarget = create_render_target({w, h, {GL_RGBA16F}, GL_DEPTH_COMPONENT32F, {0.1f, 0.1f, 0.12f, 1.0f}});
    bloomA = create_render_target({hw, hh, {GL_RGBA16F}, 0, {0, 0, 0, 0}});
    bloomB = create_render_target({hw, hh, {GL_RGBA16F}, 0, {0, 0, 0, 0}});
    dofA = create_render_target({hw, hh, {GL_RGBA16F}, 0, {0, 0, 0, 0}});
    dofB = create_render_target({hw, hh, {GL_RGBA16F}, 0, {0, 0, 0, 0}});
    for (RenderTargetHandle t : {hdrTarget, bloomA, bloomB, dofA, dofB})
    {
        glBindTexture(GL_TEXTURE_2D, textures[targets[t].colors[0]].handle);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    }
    if (lum64 == invalid_handle)
    {
        lum64 = create_render_target({64, 64, {GL_RGBA16F}, 0, {0, 0, 0, 0}});
        lum16 = create_render_target({16, 16, {GL_RGBA16F}, 0, {0, 0, 0, 0}});
        lum4 = create_render_target({4, 4, {GL_RGBA16F}, 0, {0, 0, 0, 0}});
        lum1 = create_render_target({1, 1, {GL_RGBA16F}, 0, {0, 0, 0, 0}});
        expA = create_render_target({1, 1, {GL_RGBA32F}, 0, {0, 0, 0, 0}});
        expB = create_render_target({1, 1, {GL_RGBA32F}, 0, {0, 0, 0, 0}});
        expReset = true;
    }
    postW = w;
    postH = h;
}

void RenderMgr::bind_main_target(const int* vp)
{
    if (postActive)
    {
        const GpuRenderTarget& t = targets[hdrTarget];
        glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
        glViewport(0, 0, t.width, t.height);
        glDepthMask(GL_TRUE);
        glClearBufferfv(GL_COLOR, 0, &t.clearColor.x);
        const float one = 1.0f;
        glClearBufferfv(GL_DEPTH, 0, &one);
    }
    else
    {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(vp[0], vp[1], vp[2], vp[3]);
    }
}

void RenderMgr::run_post(const int* vp)
{
    const auto use = [&](ShaderHandle h)
    {
        const u32 p = shaders[h].handle;
        glUseProgram(p);
        return p;
    };
    const auto bind_tex = [&](u32 unit, TextureHandle t)
    {
        glActiveTexture(GL_TEXTURE0 + unit);
        glBindTexture(GL_TEXTURE_2D, textures[t].handle);
    };
    const auto draw_to = [&](RenderTargetHandle t)
    {
        const GpuRenderTarget& rt = targets[t];
        glBindFramebuffer(GL_FRAMEBUFFER, rt.fbo);
        glViewport(0, 0, rt.width, rt.height);
    };

    const auto blur = [&](TextureHandle src, RenderTargetHandle tmp, RenderTargetHandle dst, int iterations,
                          float spread)
    {
        const u32 p = use(postBlur);
        glUniform1i(glGetUniformLocation(p, "uSource"), 0);
        const GLint dir = glGetUniformLocation(p, "uDirection");
        TextureHandle in = src;
        for (int i = 0; i < iterations; ++i)
        {
            draw_to(tmp);
            bind_tex(0, in);
            glUniform2f(dir, spread, 0.0f);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            draw_to(dst);
            bind_tex(0, targets[tmp].colors[0]);
            glUniform2f(dir, 0.0f, spread);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            in = targets[dst].colors[0];
        }
    };

    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glBindVertexArray(postVao);

    const TextureHandle sceneTex = targets[hdrTarget].colors[0];
    const bool doBloom = post_.bloom && post_.bloomIntensity > 0.0f;
    TextureHandle exposureTex = whiteTexture;
    if (postLum != invalid_handle && postAdapt != invalid_handle)
    {
        const auto now = std::chrono::steady_clock::now();
        float dt =
            lastPostTime.time_since_epoch().count() ? std::chrono::duration<float>(now - lastPostTime).count() : 0.0f;
        lastPostTime = now;
        dt = std::clamp(dt, 0.0f, 0.25f);

        const u32 lp = use(postLum);
        glUniform1i(glGetUniformLocation(lp, "uSource"), 0);
        const GLint firstLoc = glGetUniformLocation(lp, "uFirst");
        const GLint sizeLoc = glGetUniformLocation(lp, "uDstSize");
        TextureHandle src = sceneTex;
        int first = 1;
        for (RenderTargetHandle t : {lum64, lum16, lum4, lum1})
        {
            draw_to(t);
            bind_tex(0, src);
            glUniform1i(firstLoc, first);
            glUniform2f(sizeLoc, float(targets[t].width), float(targets[t].height));
            glUniform4f(glGetUniformLocation(lp, "uMeter"), post_.exposureMeterOffset.x, post_.exposureMeterOffset.y,
                        post_.exposureMeterScale.x, post_.exposureMeterScale.y);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            src = targets[t].colors[0];
            first = 0;
        }

        const RenderTargetHandle prev = expFlip ? expB : expA;
        const RenderTargetHandle next = expFlip ? expA : expB;
        expFlip = !expFlip;
        const u32 ap = use(postAdapt);
        draw_to(next);
        bind_tex(0, targets[lum1].colors[0]);
        bind_tex(1, targets[prev].colors[0]);
        glUniform1i(glGetUniformLocation(ap, "uAvg"), 0);
        glUniform1i(glGetUniformLocation(ap, "uPrev"), 1);
        glUniform4f(glGetUniformLocation(ap, "uParams"), post_.exposureMid, post_.exposureBlendUp,
                    post_.exposureBlendDown, dt * 60.0f);
        glUniform2f(glGetUniformLocation(ap, "uRange"), post_.exposureMin, post_.exposureMax);
        glUniform1f(glGetUniformLocation(ap, "uFixed"), post_.autoExposure ? 0.0f : post_.exposure);
        glUniform1f(glGetUniformLocation(ap, "uReset"), expReset ? 1.0f : 0.0f);
        expReset = false;
        glDrawArrays(GL_TRIANGLES, 0, 3);
        exposureTex = targets[next].colors[0];
    }

    if (doBloom)
    {
        draw_to(bloomA);
        const u32 p = use(postBright);
        glUniform1i(glGetUniformLocation(p, "uSource"), 0);
        glUniform1f(glGetUniformLocation(p, "uThreshold"), post_.bloomThreshold);
        glUniform4f(glGetUniformLocation(p, "uBalance"), post_.bloomBalance.x, post_.bloomBalance.y,
                    post_.bloomBalance.z, post_.bloomLuminance);
        bind_tex(1, exposureTex);
        glUniform1i(glGetUniformLocation(p, "uExposure"), 1);
        bind_tex(0, sceneTex);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        blur(targets[bloomA].colors[0], bloomB, bloomA, std::max(1, post_.bloomIterations), std::max(post_.bloomExpand, 0.01f));
    }
    if (post_.dof)
        blur(sceneTex, dofA, dofB, 2, 1.0f);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    const u32 p = use(postComposite);
    glUniform1i(glGetUniformLocation(p, "uScene"), 0);
    glUniform1i(glGetUniformLocation(p, "uBloom"), 1);
    glUniform1i(glGetUniformLocation(p, "uDof"), 2);
    glUniform1i(glGetUniformLocation(p, "uDepth"), 3);
    glUniform4f(glGetUniformLocation(p, "uPost"), doBloom ? post_.bloomIntensity : 0.0f, post_.dof ? 1.0f : 0.0f,
                post_.dofStart, post_.dofEnd);
    glUniform1f(glGetUniformLocation(p, "uDofLevel"), post_.dofLevel);
    const auto curve = globalTextures.find("ccCurve");
    bind_tex(4, curve != globalTextures.end() ? curve->second : whiteTexture);
    glUniform1i(glGetUniformLocation(p, "ccCurve"), 4);
    bind_tex(5, exposureTex);
    glUniform1i(glGetUniformLocation(p, "uExposure"), 5);
    bind_tex(0, sceneTex);
    bind_tex(1, targets[bloomA].colors[0]);
    bind_tex(2, targets[dofB].colors[0]);
    bind_tex(3, targets[hdrTarget].depth);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    glBindVertexArray(0);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
}