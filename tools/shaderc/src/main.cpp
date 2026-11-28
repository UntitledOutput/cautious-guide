#include "shaderc/shader_compiler.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace
{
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
                             "[--program <name>] [--include-dir <dir>] [--depfile <file>]\n");
        return 2;
    }
}

int main(int argc, char* argv[])
{
    std::string manifest, sourceDir, outDir, only, depfile;
    std::vector<std::string> includeDirs;
    for (int i = 1; i < argc; ++i)
    {
        const std::string_view a = argv[i];
        if (i + 1 >= argc)
            return usage();
        const std::string v = argv[++i];
        if (a == "--manifest")
            manifest = v;
        else if (a == "--source-dir")
            sourceDir = v;
        else if (a == "--out-dir")
            outDir = v;
        else if (a == "--program")
            only = v;
        else if (a == "--include-dir")
            includeDirs.push_back(v);
        else if (a == "--depfile")
            depfile = v;
        else
            return usage();
    }
    if (manifest.empty() || sourceDir.empty() || outDir.empty())
        return usage();

    std::vector<shaderc::ProgramSpec> specs;
    std::string error;
    if (!shaderc::read_manifest(manifest, sourceDir, specs, error))
    {
        std::fprintf(stderr, "[shaderc] %s\n", error.c_str());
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
            std::fprintf(stderr, "[shaderc] %s failed:\n%s\n", spec.name.c_str(), log.c_str());
            ++failures;
            continue;
        }
        if (!shaderc::write_program(program, outDir, &error))
        {
            std::fprintf(stderr, "[shaderc] %s\n", error.c_str());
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
            d << " " << escape(std::filesystem::absolute(manifest).generic_string()) << "\n";
        }
    }
    if (!only.empty() && compiled + failures == 0)
    {
        std::fprintf(stderr, "[shaderc] no program named %s in %s\n", only.c_str(), manifest.c_str());
        return 1;
    }
    return failures ? 1 : 0;
}
