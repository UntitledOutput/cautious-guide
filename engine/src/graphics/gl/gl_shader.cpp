#include "graphics/gl/gl_device.hpp"

#include <glad/glad.h>

#include <algorithm>
#include <format>
#include <stdexcept>
#include <string>
#include <vector>

namespace graphics::gl
{
    namespace
    {
        constexpr GLuint material_binding = 0;
        constexpr GLuint camera_binding = 1;
        constexpr GLuint object_binding = 2;
        constexpr GLuint params_binding = 3;
        constexpr GLuint scene_binding = 5;
        constexpr GLuint first_extra_block_binding = 6;

        constexpr GLuint joint_binding = 3;
        constexpr GLuint instance_binding = 4;
        constexpr GLuint first_user_ssbo_binding = 5;

        GLenum stage_enum(rhi::ShaderStage s)
        {
            switch (s)
            {
                case rhi::ShaderStage::Vertex:
                    return GL_VERTEX_SHADER;
                case rhi::ShaderStage::Fragment:
                    return GL_FRAGMENT_SHADER;
                case rhi::ShaderStage::Compute:
                    return GL_COMPUTE_SHADER;
            }
            return GL_VERTEX_SHADER;
        }

        const char* stage_name(GLenum type)
        {
            return type == GL_VERTEX_SHADER ? "vertex" : type == GL_FRAGMENT_SHADER ? "fragment" : "compute";
        }

        GLuint compile_stage(GLenum type, const std::string& src)
        {
            const GLuint shader = glCreateShader(type);
            const char* text = src.c_str();
            glShaderSource(shader, 1, &text, nullptr);
            glCompileShader(shader);

            GLint ok = 0;
            glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
            if (!ok)
            {
                GLint len = 0;
                glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &len);
                std::string log(size_t(std::max(len, 1)), '\0');
                glGetShaderInfoLog(shader, len, nullptr, log.data());
                glDeleteShader(shader);
                throw std::runtime_error(
                    std::format("[shader] {} compile failed:\n{}\n", stage_name(type), log.c_str()));
            }
            return shader;
        }

        rhi::ParamType param_type(GLenum type)
        {
            switch (type)
            {
                case GL_FLOAT:
                    return rhi::ParamType::Float;
                case GL_FLOAT_VEC2:
                    return rhi::ParamType::Vec2;
                case GL_FLOAT_VEC3:
                    return rhi::ParamType::Vec3;
                case GL_FLOAT_VEC4:
                    return rhi::ParamType::Vec4;
                case GL_INT:
                    return rhi::ParamType::Int;
                case GL_INT_VEC2:
                    return rhi::ParamType::IVec2;
                case GL_INT_VEC3:
                    return rhi::ParamType::IVec3;
                case GL_INT_VEC4:
                    return rhi::ParamType::IVec4;
                case GL_UNSIGNED_INT:
                    return rhi::ParamType::UInt;
                case GL_UNSIGNED_INT_VEC2:
                    return rhi::ParamType::UVec2;
                case GL_UNSIGNED_INT_VEC3:
                    return rhi::ParamType::UVec3;
                case GL_UNSIGNED_INT_VEC4:
                    return rhi::ParamType::UVec4;
                case GL_BOOL:
                    return rhi::ParamType::Bool;
                case GL_FLOAT_MAT4:
                    return rhi::ParamType::Mat4;
                default:
                    return rhi::ParamType::Unknown;
            }
        }

        u32 param_size(rhi::ParamType t)
        {
            switch (t)
            {
                case rhi::ParamType::Float:
                case rhi::ParamType::Int:
                case rhi::ParamType::UInt:
                case rhi::ParamType::Bool:
                    return 4;
                case rhi::ParamType::Vec2:
                case rhi::ParamType::IVec2:
                case rhi::ParamType::UVec2:
                    return 8;
                case rhi::ParamType::Vec3:
                case rhi::ParamType::IVec3:
                case rhi::ParamType::UVec3:
                    return 12;
                case rhi::ParamType::Vec4:
                case rhi::ParamType::IVec4:
                case rhi::ParamType::UVec4:
                    return 16;
                case rhi::ParamType::Mat4:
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

        std::string resource_name(GLuint program, GLenum iface, GLuint index, GLint len)
        {
            std::string name(size_t(len), '\0');
            glGetProgramResourceName(program, iface, index, len, nullptr, name.data());
            name.resize(size_t(len - 1));
            return name;
        }
    }

    GLuint compile_program(const rhi::ShaderDesc& desc, bool& compute)
    {
        if (desc.kind != rhi::ShaderCodeKind::GlslSource && desc.kind != rhi::ShaderCodeKind::Glsl)
            throw std::runtime_error("[shader] the OpenGL backend only takes GLSL");

        compute = false;
        std::vector<GLuint> stages;
        try
        {
            for (const rhi::ShaderStageCode& s : desc.stages)
            {
                compute |= s.stage == rhi::ShaderStage::Compute;
                stages.push_back(compile_stage(stage_enum(s.stage), s.code));
            }
        }
        catch (...)
        {
            for (GLuint s : stages)
                glDeleteShader(s);
            throw;
        }

        const GLuint program = glCreateProgram();
        for (GLuint s : stages)
            glAttachShader(program, s);
        glLinkProgram(program);
        for (GLuint s : stages)
            glDeleteShader(s);

        GLint ok = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &ok);
        if (!ok)
        {
            GLint len = 0;
            glGetProgramiv(program, GL_INFO_LOG_LENGTH, &len);
            std::string log(size_t(std::max(len, 1)), '\0');
            glGetProgramInfoLog(program, len, nullptr, log.data());
            glDeleteProgram(program);
            throw std::runtime_error(std::format("[shader] link failed:\n{}\n", log.c_str()));
        }
        return program;
    }

    rhi::ShaderReflection reflect_program(GLuint program, bool compute)
    {
        rhi::ShaderReflection out;

        GLint blockCount = 0;
        glGetProgramInterfaceiv(program, GL_UNIFORM_BLOCK, GL_ACTIVE_RESOURCES, &blockCount);
        GLuint nextBlock = first_extra_block_binding;
        for (GLint b = 0; b < blockCount; ++b)
        {
            const GLenum nameProp = GL_NAME_LENGTH;
            GLint len = 0;
            glGetProgramResourceiv(program, GL_UNIFORM_BLOCK, GLuint(b), 1, &nameProp, 1, nullptr, &len);
            const std::string name = resource_name(program, GL_UNIFORM_BLOCK, GLuint(b), len);

            GLuint binding;
            if (name == "Material")
                binding = material_binding;
            else if (name == "Camera")
                binding = camera_binding;
            else if (name == "Object")
                binding = object_binding;
            else if (name == "Params")
                binding = params_binding;
            else if (name == "Scene")
                binding = scene_binding;
            else
                binding = nextBlock++;
            glUniformBlockBinding(program, GLuint(b), binding);

            const GLenum blockProps[] = {GL_BUFFER_DATA_SIZE, GL_NUM_ACTIVE_VARIABLES};
            GLint blockInfo[2];
            glGetProgramResourceiv(program, GL_UNIFORM_BLOCK, GLuint(b), 2, blockProps, 2, nullptr, blockInfo);

            rhi::ShaderBinding sb;
            sb.name = name;
            sb.kind = rhi::BindingKind::UniformBuffer;
            sb.slot = binding;
            sb.size = u32(blockInfo[0]);

            std::vector<GLint> vars(static_cast<size_t>(blockInfo[1]));
            const GLenum activeVars = GL_ACTIVE_VARIABLES;
            if (!vars.empty())
                glGetProgramResourceiv(program, GL_UNIFORM_BLOCK, GLuint(b), 1, &activeVars, GLsizei(vars.size()),
                                       nullptr, vars.data());
            for (GLint v : vars)
            {
                const GLenum props[] = {GL_OFFSET, GL_TYPE, GL_NAME_LENGTH};
                GLint info[3];
                glGetProgramResourceiv(program, GL_UNIFORM, GLuint(v), 3, props, 3, nullptr, info);
                const rhi::ParamType type = param_type(GLenum(info[1]));
                sb.members.push_back(
                    {resource_name(program, GL_UNIFORM, GLuint(v), info[2]), u32(info[0]), param_size(type), type});
            }
            out.bindings.push_back(std::move(sb));
        }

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
            rhi::ShaderBinding sb;
            sb.name = std::move(name);
            sb.kind = rhi::BindingKind::StorageBuffer;
            sb.slot = binding;
            out.bindings.push_back(std::move(sb));
        }

        GLint count = 0;
        glGetProgramInterfaceiv(program, GL_UNIFORM, GL_ACTIVE_RESOURCES, &count);
        u32 unit = 0, imageUnit = 0;
        for (GLint i = 0; i < count; ++i)
        {
            const GLenum props[] = {GL_TYPE, GL_BLOCK_INDEX, GL_LOCATION, GL_NAME_LENGTH};
            GLint info[4];
            glGetProgramResourceiv(program, GL_UNIFORM, GLuint(i), 4, props, 4, nullptr, info);
            if (info[1] != -1)
                continue;

            if (is_sampler(GLenum(info[0])))
            {
                glProgramUniform1i(program, info[2], GLint(unit));
                rhi::ShaderBinding sb;
                sb.name = resource_name(program, GL_UNIFORM, GLuint(i), info[3]);
                sb.kind = rhi::BindingKind::Texture;
                sb.slot = unit++;
                sb.textureType = GLenum(info[0]) == GL_SAMPLER_CUBE ? rhi::TextureType::Cube : rhi::TextureType::Tex2D;
                out.bindings.push_back(std::move(sb));
            }
            else if (is_image(GLenum(info[0])))
            {
                glProgramUniform1i(program, info[2], GLint(imageUnit));
                rhi::ShaderBinding sb;
                sb.name = resource_name(program, GL_UNIFORM, GLuint(i), info[3]);
                sb.kind = rhi::BindingKind::StorageImage;
                sb.slot = imageUnit++;
                out.bindings.push_back(std::move(sb));
            }
        }

        if (compute)
        {
            GLint size[3] = {1, 1, 1};
            glGetProgramiv(program, GL_COMPUTE_WORK_GROUP_SIZE, size);
            for (int i = 0; i < 3; ++i)
                out.localSize[i] = u32(size[i]);
        }
        return out;
    }
}
