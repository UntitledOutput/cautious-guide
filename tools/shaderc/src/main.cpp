#include "shaderc/dksh.hpp"
#include "shaderc/shader_compiler.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    template<typename ... Args>
std::string string_format(const std::string& format, Args ... args) {
        int size_s = std::snprintf(nullptr, 0, format.c_str(), args ...) + 1;
        if (size_s <= 0) {
            throw std::runtime_error("Error during formatting.");
        }

        auto size = static_cast<size_t>(size_s);
        std::unique_ptr<char[]> buf(new char[size]);
        std::snprintf(buf.get(), size, format.c_str(), args ...);

        return std::string(buf.get(), buf.get() + size - 1);
    }

    std::string escape(const std::string& path)
    {
        std::string out;
        for (char c : path)
        {
            if (c == ' ' || c == '#')
                out += '\\';
            out += c;
        }
        return out;
    }

    int usage()
    {
        std::fprintf(stderr, "usage: shaderc --manifest <programs.json> --source-dir <dir> --out-dir <dir> "
                             "[--program <name>] [--include-dir <dir>] [--depfile <file>] [--uam <path>]");
        return 2;
    }
}

int main(int argc, char* argv[])
{
    std::string manifest, outDir, only, depfile, uam;
    std::vector<std::string> sourceDirs, includeDirs;
    for (int i = 1; i < argc; ++i)
    {
        const std::string_view a = argv[i];
        if (i + 1 >= argc)
            return usage();
        const std::string v = argv[++i];
        if (a == "--manifest")
            manifest = v;
        else if (a == "--source-dir")
            sourceDirs.push_back(v);
        else if (a == "--out-dir")
            outDir = v;
        else if (a == "--program")
            only = v;
        else if (a == "--include-dir")
            includeDirs.push_back(v);
        else if (a == "--depfile")
            depfile = v;
        else if (a == "--uam")
            uam = v;
        else
            return usage();
    }
    if (manifest.empty() || sourceDirs.empty() || outDir.empty())
        return usage();

    std::vector<shaderc::ProgramSpec> specs;
    std::string error;
    if (!shaderc::read_manifest(manifest, sourceDirs, specs, error))
    {
        std::cerr << string_format("[shaderc] %s", error.c_str());
        return 1;
    }

    int failures = 0, compiled = 0;
    for (const shaderc::ProgramSpec& spec : specs)
    {
        if (!only.empty() && spec.name != only)
            continue;
        shaderc::Program program;
        std::string log;
        if (!shaderc::compile_program(spec, includeDirs, program, log))
        {
            std::cerr << string_format("[shaderc] %s failed:%s", spec.name.c_str(), log.c_str());
            ++failures;
            continue;
        }
        if (!uam.empty() && !shaderc::compile_dksh(program, uam, log))
        {
            std::cerr << string_format("[shaderc] %s", log.c_str());
            ++failures;
            continue;
        }

        const shaderc::Outputs outputs =
            uam.empty() ? shaderc::Outputs::All : shaderc::Outputs::Glsl | shaderc::Outputs::Dksh;
        if (!shaderc::write_program(program, outDir, &error, outputs))
        {
            std::cerr << string_format("[shaderc] %s", error.c_str());
            ++failures;
            continue;
        }
        ++compiled;
        if (!depfile.empty())
        {
            std::ofstream d(depfile);
            d << escape((std::filesystem::path(outDir) / (program.name + ".json")).generic_string()) << ":";
            for (const std::string& s : program.sources)
                d << " " << escape(s);
            d << " " << escape(std::filesystem::absolute(manifest).generic_string()) << "";
        }
    }
    if (!only.empty() && compiled + failures == 0)
    {
        std::cerr << string_format("[shaderc] no program named %s in %s", only.c_str(), manifest.c_str());
        return 1;
    }
    return failures ? 1 : 0;
}
