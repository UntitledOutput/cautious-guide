#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace shaderc
{
    enum class Stage : std::uint8_t
    {
        Vertex,
        Fragment,
        Compute
    };

    void set_precise_math_prefixes(std::vector<std::string> prefixes);
    bool requires_precise_math(std::string_view program);

    const char* stage_name(Stage s);
    bool parse_stage(const std::string& name, Stage& out);

    struct StageOutput
    {
        Stage stage = Stage::Vertex;
        std::string source;
        std::vector<std::uint32_t> spirv;
        std::string glsl;
        std::string msl;
        std::string dksh; // compiled by uam for deko3d
        std::string mslEntry = "main0";
    };

    struct Member
    {
        std::string name;
        std::uint32_t offset = 0;
        std::uint32_t size = 0;
        std::string type;
    };

    struct GlUnit
    {
        int unit = -1;
        std::string sampler;
    };

    struct Resource
    {
        std::string name;
        std::string kind;
        std::uint32_t set = 0;
        std::uint32_t binding = 0;
        std::uint32_t size = 0;
        std::vector<Member> members;
        std::string dim = "2d";
        std::string format;
        std::string access;
        bool combined = false;
        int gl = -1;
        std::vector<GlUnit> glUnits;
        int msl = -1;
        int mslSampler = -1;
        std::vector<std::string> stages;
    };

    struct Program
    {
        std::string name;
        bool compute = false;
        std::vector<std::string> sources;
        std::map<std::string, std::string> stageSources;
        std::array<std::uint32_t, 3> localSize{1, 1, 1};
        std::vector<StageOutput> stages;
        std::vector<Resource> resources;
        std::vector<std::pair<std::string, std::uint32_t>> vertexInputs;
    };

    std::string stage_file(const std::string& program, Stage s, const char* extension);
    enum class Outputs : std::uint8_t
    {
        Spirv = 1,
        Glsl = 2,
        Msl = 4,
        All = 7, // everything shaderc makes by itself
        Dksh = 8
    };
    constexpr Outputs operator|(Outputs a, Outputs b) { return Outputs(std::uint8_t(a) | std::uint8_t(b)); }
    constexpr bool has(Outputs set, Outputs o) { return (std::uint8_t(set) & std::uint8_t(o)) != 0; }

    bool write_program(const Program& p, const std::string& directory, std::string* error,
                       Outputs outputs = Outputs::All);
    bool read_program(const std::string& directory, const std::string& name, Program& out, std::string* error);

    // one file next to the folder that read_program uses instead when its there
    std::string program_pack(const std::string& directory);
    bool pack_programs(const std::string& directory, std::string* error);
}
