#pragma once

#include "graphics/render.hpp"

#include <glad/glad.h>

#include <cstddef>
#include <string>

namespace graphics::gl
{
    constexpr u32 initial_vertex_cap = 1 << 16;
    constexpr u32 initial_index_cap = 1 << 18;

    constexpr GLuint material_binding = 0;
    constexpr GLuint camera_binding = 1;
    constexpr GLuint object_binding = 2;
    constexpr GLuint scene_binding = 5;

    struct AttribInfo
    {
        VertexFormat flag;
        GLint components;
        GLuint offset;
        bool is_int = false;
    };

    constexpr AttribInfo attribs[] = {{VertexFormat::Position, 3, offsetof(Vertex, position)},
                                      {VertexFormat::Normal, 3, offsetof(Vertex, normal)},
                                      {VertexFormat::UV0, 2, offsetof(Vertex, uv0)},
                                      {VertexFormat::Joints, 4, offsetof(Vertex, joints), true},
                                      {VertexFormat::Weights, 4, offsetof(Vertex, weights)},
                                      {VertexFormat::UV1, 2, offsetof(Vertex, uv1)}};

    constexpr GLuint joint_binding = 3;
    constexpr GLuint params_binding = 3;
    constexpr GLuint instance_binding = 4;
    constexpr GLuint first_user_ssbo_binding = 5;

    struct ObjectData
    {
        math::mat4 model;
        u32 jointOffset;
        u32 jointCount;
        u32 pad[2];
    };

    u32 make_buffer(GLsizeiptr bytes);
    u32 make_shader(GLenum type, const char* src);
    u32 make_program(u32* shaders, int shader_count);
    u32 make_compute_shader(const graphics::ComputeShaderDescriptor& c);
    u32 make_texture(const graphics::TextureDescriptor& d, GLenum& internalOut);
    u32 make_attachment(int width, int height, GLenum internal);
    void apply_state(const graphics::RenderState& s, graphics::RenderState& cur, bool force);
    u32 grow_buffer(u32 old, GLsizeiptr usedBytes, GLsizeiptr newBytes);
    void upload(u32 buf, GLintptr offset, GLsizeiptr bytes, const void* data);
    u32 grow_cap(u32 cap, u32 needed);
    u32 gl_type_size(GLenum type);
    bool is_sampler(GLenum type);
    bool is_image(GLenum type);
    std::string resource_name(u32 program, GLenum iface, GLuint index, GLint len);
    graphics::ShaderLayout reflect(u32 program, const char* paramBlock, GLuint paramBinding);
}
