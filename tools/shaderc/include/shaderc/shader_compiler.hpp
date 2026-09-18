#pragma once

#include "shaderc/shader_program.hpp"

#include <map>
#include <string>
#include <vector>

namespace shaderc
{
    struct ProgramSpec
    {
        std::string name;
        std::map<Stage, std::string> stages;
        std::map<Stage, std::string> texts;
    };

    bool read_manifest(const std::string& manifestPath, const std::string& sourceDir, std::vector<ProgramSpec>& out,
                       std::string& error);
    bool read_manifest(const std::string& manifestPath, const std::vector<std::string>& sourceDirs,
                       std::vector<ProgramSpec>& out, std::string& error);
    ProgramSpec spec_from_program(const Program& p);
    bool compile_program(const ProgramSpec& spec, const std::vector<std::string>& includeDirs, Program& out,
                         std::string& log);
}
