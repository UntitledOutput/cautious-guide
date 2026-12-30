#pragma once

#include "shaderc/shader_program.hpp"

#include <string>

namespace shaderc
{
    // the uam to use: ENGINE_UAM first then devkitPro then the path
    std::string find_uam();

    // uam is another program so this isn't available on the Switch itself
    bool compile_dksh(Program& program, const std::string& uam, std::string& log);
}
