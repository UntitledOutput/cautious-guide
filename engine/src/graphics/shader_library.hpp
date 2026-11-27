#pragma once

#include "graphics/rhi/rhi_device.hpp"

#include <shaderc/shader_program.hpp>
#include <string>

namespace graphics
{
    std::string shader_directory();
    bool load_shader_program(const std::string& name, shaderc::Program& out, std::string& error);
    bool compile_shader_program(const shaderc::Program& current, shaderc::Program& out, std::string& log);
    bool can_compile_shaders();
    rhi::ShaderDesc shader_desc(const shaderc::Program& p, rhi::Backend backend);
    rhi::ShaderReflection shader_reflection(const shaderc::Program& p, rhi::Backend backend);
}
