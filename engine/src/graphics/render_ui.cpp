#include "graphics/gl_internal.hpp"
#include "graphics/render.hpp"

#include <glad/glad.h>

#include <algorithm>
#include <cstddef>

using namespace graphics;
using namespace graphics::gl;

namespace
{
    GLenum gl_factor(BlendFactor f)
    {
        switch (f)
        {
            case BlendFactor::Zero: return GL_ZERO;
            case BlendFactor::One: return GL_ONE;
            case BlendFactor::DstColor: return GL_DST_COLOR;
            case BlendFactor::InvDstColor: return GL_ONE_MINUS_DST_COLOR;
            case BlendFactor::SrcAlpha: return GL_SRC_ALPHA;
            case BlendFactor::InvSrcAlpha: return GL_ONE_MINUS_SRC_ALPHA;
            case BlendFactor::DstAlpha: return GL_DST_ALPHA;
            case BlendFactor::InvDstAlpha: return GL_ONE_MINUS_DST_ALPHA;
            case BlendFactor::SrcColor: return GL_SRC_COLOR;
            case BlendFactor::InvSrcColor: return GL_ONE_MINUS_SRC_COLOR;
        }
        return GL_ONE;
    }

    GLenum gl_op(BlendOp o)
    {
        switch (o)
        {
            case BlendOp::Subtract: return GL_FUNC_SUBTRACT;
            case BlendOp::ReverseSubtract: return GL_FUNC_REVERSE_SUBTRACT;
            case BlendOp::Min: return GL_MIN;
            case BlendOp::Max: return GL_MAX;
            default: return GL_FUNC_ADD;
        }
    }

    GLint gl_wrap(UiWrap w)
    {
        return w == UiWrap::Repeat ? GL_REPEAT : w == UiWrap::Mirror ? GL_MIRRORED_REPEAT : GL_CLAMP_TO_EDGE;
    }
}

void RenderMgr::submit_ui_quad(const std::array<UiVertex, 4>& quad, const UiDrawState& state)
{
    if (uiBatches.empty() || !(uiBatches.back().state == state))
        uiBatches.push_back({state, u32(uiVertices.size()), 0});
    for (int i : {0, 1, 2, 2, 1, 3})
        uiVertices.push_back(quad[i]);
    uiBatches.back().count += 6;
}

void RenderMgr::render_ui(const int* vp)
{
    if (uiBatches.empty() || uiShader == invalid_handle)
    {
        uiVertices.clear();
        uiBatches.clear();
        return;
    }

    if (!uiVao)
    {
        glGenVertexArrays(1, &uiVao);
        glGenBuffers(1, &uiVbo);
        glBindVertexArray(uiVao);
        glBindBuffer(GL_ARRAY_BUFFER, uiVbo);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(UiVertex),
                              reinterpret_cast<const void*>(offsetof(UiVertex, position)));
        for (int t = 0; t < ui_max_textures; ++t)
        {
            glEnableVertexAttribArray(GLuint(1 + t));
            glVertexAttribPointer(GLuint(1 + t), 2, GL_FLOAT, GL_FALSE, sizeof(UiVertex),
                                  reinterpret_cast<const void*>(offsetof(UiVertex, uv) + sizeof(math::vec2) * t));
        }
        glEnableVertexAttribArray(GLuint(1 + ui_max_textures));
        glVertexAttribPointer(GLuint(1 + ui_max_textures), 4, GL_FLOAT, GL_FALSE, sizeof(UiVertex),
                              reinterpret_cast<const void*>(offsetof(UiVertex, color)));
    }

    glBindVertexArray(uiVao);
    glBindBuffer(GL_ARRAY_BUFFER, uiVbo);
    const size_t bytes = uiVertices.size() * sizeof(UiVertex);
    if (bytes > uiVboCap)
    {
        uiVboCap = bytes * 2;
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(uiVboCap), nullptr, GL_STREAM_DRAW);
    }
    glBufferSubData(GL_ARRAY_BUFFER, 0, GLsizeiptr(bytes), uiVertices.data());

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glEnable(GL_BLEND);

    const u32 p = shaders[uiShader].handle;
    glUseProgram(p);
    glUniform2f(glGetUniformLocation(p, "uHalfCanvas"), uiCanvas.x * 0.5f, uiCanvas.y * 0.5f);
    glUniform1i(glGetUniformLocation(p, "uTexture0"), 0);
    glUniform1i(glGetUniformLocation(p, "uTexture1"), 1);
    glUniform1i(glGetUniformLocation(p, "uTexture2"), 2);
    const GLint blackLoc = glGetUniformLocation(p, "uBlack");
    const GLint whiteLoc = glGetUniformLocation(p, "uWhite");
    const GLint countLoc = glGetUniformLocation(p, "uTextureCount");
    const GLint colorLoc = glGetUniformLocation(p, "uColorCombine");
    const GLint alphaLoc = glGetUniformLocation(p, "uAlphaCombine");
    const GLint shadeLoc = glGetUniformLocation(p, "uShade");
    const GLint alphaTestLoc = glGetUniformLocation(p, "uAlphaTest");

    for (const UiBatch& b : uiBatches)
    {
        const UiDrawState& s = b.state;
        for (int t = 0; t < ui_max_textures; ++t)
        {
            const bool valid = t < s.textureCount && s.textures[t] != invalid_handle && s.textures[t] < textures.size();
            glActiveTexture(GL_TEXTURE0 + t);
            glBindTexture(GL_TEXTURE_2D, textures[valid ? s.textures[t] : whiteTexture].handle);
            if (valid)
            {
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, gl_wrap(s.wrapS[t]));
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, gl_wrap(s.wrapT[t]));
            }
        }
        glUniform4f(blackLoc, s.black.x, s.black.y, s.black.z, s.black.w);
        glUniform4f(whiteLoc, s.white.x, s.white.y, s.white.z, s.white.w);
        glUniform1i(countLoc, s.textureCount);
        glUniform2i(colorLoc, int(s.colorCombine[0]), int(s.colorCombine[1]));
        glUniform2i(alphaLoc, int(s.alphaCombine[0]), int(s.alphaCombine[1]));
        glUniform1i(shadeLoc, int(s.shade));
        glUniform2f(alphaTestLoc, float(s.alphaFunc), s.alphaRef);
        glBlendEquation(gl_op(s.op));
        glBlendFunc(gl_factor(s.src), gl_factor(s.dst));
        if (s.clipped)
        {
            const float sx = float(vp[2]) / uiCanvas.x, sy = float(vp[3]) / uiCanvas.y;
            const float x0 = (s.clip.x + uiCanvas.x * 0.5f) * sx, x1 = (s.clip.z + uiCanvas.x * 0.5f) * sx;
            const float y0 = (s.clip.y + uiCanvas.y * 0.5f) * sy, y1 = (s.clip.w + uiCanvas.y * 0.5f) * sy;
            glEnable(GL_SCISSOR_TEST);
            glScissor(vp[0] + GLint(x0), vp[1] + GLint(y0), GLsizei(std::max(0.0f, x1 - x0)),
                      GLsizei(std::max(0.0f, y1 - y0)));
        }
        else
            glDisable(GL_SCISSOR_TEST);
        glDrawArrays(GL_TRIANGLES, GLint(b.first), GLsizei(b.count));
    }

    glDisable(GL_SCISSOR_TEST);
    glActiveTexture(GL_TEXTURE0);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glBindVertexArray(0);

    uiVertices.clear();
    uiBatches.clear();
}