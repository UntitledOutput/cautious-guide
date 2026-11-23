#include "graphics/gl_internal.hpp"

#include <glad/glad.h>

#include <algorithm>
#include <format>
#include <stdexcept>
#include <string>
#include <vector>

namespace graphics::gl
{
    u32 make_buffer(GLsizeiptr bytes)
    {
        u32 buf = 0;
        glGenBuffers(1, &buf);
        glBindBuffer(GL_COPY_WRITE_BUFFER, buf);
        glBufferStorage(GL_COPY_WRITE_BUFFER, bytes, nullptr, GL_DYNAMIC_STORAGE_BIT);
        return buf;
    }

    u32 make_shader(GLenum type, const char* src)
    {
        u32 shader = glCreateShader(type);
        glShaderSource(shader, 1, &src, NULL);
        glCompileShader(shader);

        GLint ok = 0;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (!ok)
        {
            GLint len = 0;
            glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &len);
            std::string log(size_t(std::max(len, 1)), '\0');
            glGetShaderInfoLog(shader, len, nullptr, log.data());
            throw std::runtime_error(std::format("[shader] {} compile failed:\n{}\n",
                                                 type == GL_VERTEX_SHADER     ? "vertex"
                                                 : type == GL_FRAGMENT_SHADER ? "fragment"
                                                                              : "compute",
                                                 log.c_str()));
        }
        return shader;
    }

    u32 make_program(u32* shaders, int shader_count)
    {
        u32 program = glCreateProgram();

        for (int i = 0; i < shader_count; i++)
        {
            glAttachShader(program, shaders[i]);
        }

        glLinkProgram(program);

        GLint ok = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &ok);
        if (!ok)
        {
            GLint len = 0;
            glGetProgramiv(program, GL_INFO_LOG_LENGTH, &len);
            std::string log(size_t(std::max(len, 1)), '\0');
            glGetProgramInfoLog(program, len, nullptr, log.data());
            throw std::runtime_error(std::format("[shader] link failed:\n{}\n", log.c_str()));
        }

        for (int i = 0; i < shader_count; i++)
        {
            glDeleteShader(shaders[i]);
        }

        return program;
    }

    u32 make_compute_shader(const graphics::ComputeShaderDescriptor& c)
    {
        u32 shader = make_shader(GL_COMPUTE_SHADER, c.computeSource.c_str());
        return make_program(&shader, 1);
    }

    u32 make_texture(const graphics::TextureDescriptor& d, GLenum& internalOut)
    {
        GLenum internal = GL_RGBA8;
        switch (d.format)
        {
            case GL_RED:
                internal = GL_R8;
                break;
            case GL_RG:
                internal = GL_RG8;
                break;
            case GL_RGB:
                internal = d.sRGB ? GL_SRGB8 : GL_RGB8;
                break;
            case GL_RGBA:
                internal = d.sRGB ? GL_SRGB8_ALPHA8 : GL_RGBA8;
                break;
        }
        if (d.internalFormat)
            internal = d.internalFormat;
        internalOut = internal;

        u32 tex = 0;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

        if (d.is_storage)
        {
            if (d.sRGB && !d.internalFormat)
                throw std::runtime_error("sRGB formats can't be used as storage images");
            glTexStorage2D(GL_TEXTURE_2D, 1, internal, d.width, d.height);
            if (d.has_data && !d.data.empty())
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, d.width, d.height, d.format, GL_UNSIGNED_BYTE, d.data.data());
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            return tex;
        }

        glTexImage2D(GL_TEXTURE_2D, 0, GLint(internal), d.width, d.height, 0, d.format, GL_UNSIGNED_BYTE,
                     (d.has_data && !d.data.empty()) ? d.data.data() : NULL);
        if (d.generate_mips)
            glGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, d.generate_mips ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        return tex;
    }

    u32 make_attachment(int width, int height, GLenum internal)
    {
        u32 tex = 0;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexStorage2D(GL_TEXTURE_2D, 1, internal, width, height);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        return tex;
    }

    void apply_state(const graphics::RenderState& s, graphics::RenderState& cur, bool force)
    {
        if (force || s.blend != cur.blend)
        {
            if (s.blend)
            {
                glEnable(GL_BLEND);
                glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            }
            else
                glDisable(GL_BLEND);
            if (s.decal)
            {
                glEnable(GL_POLYGON_OFFSET_FILL);
                glPolygonOffset(-1.0f, -4.0f);
            }
            else
                glDisable(GL_POLYGON_OFFSET_FILL);
        }
        if (force || s.cullBack != cur.cullBack)
            s.cullBack ? glEnable(GL_CULL_FACE) : glDisable(GL_CULL_FACE);
        if (force || s.depthWrite != cur.depthWrite)
            glDepthMask(s.depthWrite ? GL_TRUE : GL_FALSE);
        if (force || s.wireframe != cur.wireframe)
            glPolygonMode(GL_FRONT_AND_BACK, s.wireframe ? GL_LINE : GL_FILL);
        cur = s;
    }

    u32 grow_buffer(u32 old, GLsizeiptr usedBytes, GLsizeiptr newBytes)
    {
        u32 buf = make_buffer(newBytes);
        glBindBuffer(GL_COPY_READ_BUFFER, old);
        glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, 0, 0, usedBytes);
        glDeleteBuffers(1, &old);
        return buf;
    }

    void upload(u32 buf, GLintptr offset, GLsizeiptr bytes, const void* data)
    {
        glBindBuffer(GL_COPY_WRITE_BUFFER, buf);
        glBufferSubData(GL_COPY_WRITE_BUFFER, offset, bytes, data);
    }

    u32 grow_cap(u32 cap, u32 needed)
    {
        while (cap < needed)
            cap *= 2;
        return cap;
    }

    u32 gl_type_size(GLenum type)
    {
        switch (type)
        {
            case GL_FLOAT:
            case GL_INT:
            case GL_UNSIGNED_INT:
            case GL_BOOL:
                return 4;
            case GL_FLOAT_VEC2:
            case GL_INT_VEC2:
            case GL_UNSIGNED_INT_VEC2:
                return 8;
            case GL_FLOAT_VEC3:
            case GL_INT_VEC3:
            case GL_UNSIGNED_INT_VEC3:
                return 12;
            case GL_FLOAT_VEC4:
            case GL_INT_VEC4:
            case GL_UNSIGNED_INT_VEC4:
                return 16;
            case GL_FLOAT_MAT4:
                return 64;
            default:
                return 0;
        }
    }

    bool is_sampler(GLenum type)
    {
        return type == GL_SAMPLER_2D || type == GL_SAMPLER_2D_ARRAY || type == GL_SAMPLER_CUBE;
    }

    bool is_image(GLenum type)
    {
        switch (type)
        {
            case GL_IMAGE_2D:
            case GL_IMAGE_3D:
            case GL_IMAGE_2D_ARRAY:
            case GL_IMAGE_CUBE:
            case GL_INT_IMAGE_2D:
            case GL_UNSIGNED_INT_IMAGE_2D:
                return true;
            default:
                return false;
        }
    }

    std::string resource_name(u32 program, GLenum iface, GLuint index, GLint len)
    {
        std::string name(len, '\0');
        glGetProgramResourceName(program, iface, index, len, nullptr, name.data());
        name.resize(len - 1);
        return name;
    }

    graphics::ShaderLayout reflect(u32 program, const char* paramBlock, GLuint paramBinding)
    {
        graphics::ShaderLayout layout;

        GLuint block = glGetProgramResourceIndex(program, GL_UNIFORM_BLOCK, paramBlock);
        if (block != GL_INVALID_INDEX)
        {
            glUniformBlockBinding(program, block, paramBinding);

            const GLenum blockProps[] = {GL_BUFFER_DATA_SIZE, GL_NUM_ACTIVE_VARIABLES};
            GLint blockInfo[2];
            glGetProgramResourceiv(program, GL_UNIFORM_BLOCK, block, 2, blockProps, 2, nullptr, blockInfo);
            layout.blockSize = u32(blockInfo[0]);

            std::vector<GLint> vars(blockInfo[1]);
            const GLenum activeVars = GL_ACTIVE_VARIABLES;
            glGetProgramResourceiv(program, GL_UNIFORM_BLOCK, block, 1, &activeVars, GLsizei(vars.size()), nullptr,
                                   vars.data());

            for (GLint v : vars)
            {
                const GLenum props[] = {GL_OFFSET, GL_TYPE, GL_NAME_LENGTH};
                GLint info[3];
                glGetProgramResourceiv(program, GL_UNIFORM, v, 3, props, 3, nullptr, info);
                layout.params[resource_name(program, GL_UNIFORM, v, info[2])] = {u32(info[0]), gl_type_size(info[1]),
                                                                                 u32(info[1])};
            }
        }

        auto bind_block = [&](const char* name, GLuint binding)
        {
            GLuint idx = glGetProgramResourceIndex(program, GL_UNIFORM_BLOCK, name);
            if (idx != GL_INVALID_INDEX)
                glUniformBlockBinding(program, idx, binding);
        };
        bind_block("Camera", camera_binding);
        bind_block("Object", object_binding);
        bind_block("Scene", scene_binding);

        GLint maxSsbo = 0;
        glGetIntegerv(GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS, &maxSsbo);

        GLint ssboCount = 0;
        glGetProgramInterfaceiv(program, GL_SHADER_STORAGE_BLOCK, GL_ACTIVE_RESOURCES, &ssboCount);
        GLuint nextSsbo = first_user_ssbo_binding;
        for (GLint i = 0; i < ssboCount; ++i)
        {
            const GLenum prop = GL_NAME_LENGTH;
            GLint len = 0;
            glGetProgramResourceiv(program, GL_SHADER_STORAGE_BLOCK, GLuint(i), 1, &prop, 1, nullptr, &len);
            std::string name = resource_name(program, GL_SHADER_STORAGE_BLOCK, GLuint(i), len);

            GLuint binding;
            if (name == "Joints")
                binding = joint_binding;
            else if (name == "Instances")
                binding = instance_binding;
            else
                binding = nextSsbo++;

            if (GLint(binding) >= maxSsbo)
                throw std::runtime_error("shader uses more storage blocks than the GPU has bindings");

            glShaderStorageBlockBinding(program, GLuint(i), binding);
            layout.storageBlocks[std::move(name)] = binding;
        }

        GLint count = 0;
        glGetProgramInterfaceiv(program, GL_UNIFORM, GL_ACTIVE_RESOURCES, &count);
        u32 unit = 0, imageUnit = 0;
        for (GLint i = 0; i < count; ++i)
        {
            const GLenum props[] = {GL_TYPE, GL_BLOCK_INDEX, GL_LOCATION, GL_NAME_LENGTH};
            GLint info[4];
            glGetProgramResourceiv(program, GL_UNIFORM, i, 4, props, 4, nullptr, info);
            if (info[1] != -1)
                continue;

            if (is_sampler(info[0]))
            {
                glProgramUniform1i(program, info[2], GLint(unit));
                layout.samplers[resource_name(program, GL_UNIFORM, i, info[3])] = unit++;
            }
            else if (is_image(info[0]))
            {
                glProgramUniform1i(program, info[2], GLint(imageUnit));
                layout.images[resource_name(program, GL_UNIFORM, i, info[3])] = imageUnit++;
            }
        }

        return layout;
    }
}
