#include "graphics/gl_internal.hpp"
#include "graphics/render.hpp"

#include <glad/glad.h>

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
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(UiVertex),
                              reinterpret_cast<const void*>(offsetof(UiVertex, uv)));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(UiVertex),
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
    glUniform1i(glGetUniformLocation(p, "uTexture"), 0);
    const GLint blackLoc = glGetUniformLocation(p, "uBlack");
    const GLint whiteLoc = glGetUniformLocation(p, "uWhite");
    const GLint texturedLoc = glGetUniformLocation(p, "uTextured");
    const GLint shadeLoc = glGetUniformLocation(p, "uShade");

    glActiveTexture(GL_TEXTURE0);
    for (const UiBatch& b : uiBatches)
    {
        const bool textured = b.state.texture != invalid_handle && b.state.texture < textures.size();
        glBindTexture(GL_TEXTURE_2D, textures[textured ? b.state.texture : whiteTexture].handle);
        if (textured)
        {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, gl_wrap(b.state.wrapS));
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, gl_wrap(b.state.wrapT));
        }
        glUniform4f(blackLoc, b.state.black.x, b.state.black.y, b.state.black.z, b.state.black.w);
        glUniform4f(whiteLoc, b.state.white.x, b.state.white.y, b.state.white.z, b.state.white.w);
        glUniform1i(texturedLoc, textured ? 1 : 0);
        glUniform1i(shadeLoc, int(b.state.shade));
        glBlendEquation(gl_op(b.state.op));
        glBlendFunc(gl_factor(b.state.src), gl_factor(b.state.dst));
        glDrawArrays(GL_TRIANGLES, GLint(b.first), GLsizei(b.count));
    }

    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glBindVertexArray(0);

    uiVertices.clear();
    uiBatches.clear();
}