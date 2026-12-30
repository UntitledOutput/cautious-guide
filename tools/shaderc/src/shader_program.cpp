#include "shaderc/shader_program.hpp"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <nlohmann/json.hpp>
#include <sstream>
#include <stdexcept>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace shaderc
{
    namespace
    {
        using nlohmann::json;

        std::mutex precise_mutex;
        std::vector<std::string> precise_prefixes;

        bool write_text(const std::filesystem::path& path, const std::string& text, std::string* error)
        {
            std::ofstream out(path, std::ios::binary);
            if (!out)
            {
                if (error)
                    *error = "can't write " + path.string();
                return false;
            }
            out << text;
            return true;
        }

        constexpr std::uint32_t pack_magic = 0x4B504853; // SHPK

        // opening thousands of small files on an sd card takes far longer than reading them
        class ProgramPack
        {
        public:
            explicit ProgramPack(const std::filesystem::path& path)
                : in(path, std::ios::binary)
            {
                std::uint32_t magic = 0, count = 0;
                if (!in || !get(magic) || !get(count) || magic != pack_magic)
                    return;

                std::error_code ec;
                const std::uint64_t whole = std::filesystem::file_size(path, ec);
                std::unordered_map<std::string, Range> found;
                for (std::uint32_t i = 0; i < count; ++i)
                {
                    std::uint32_t length = 0;
                    Range range;
                    if (!get(length) || length > 4096)
                        return;

                    std::string name(length, '\0');
                    in.read(name.data(), std::streamsize(length));
                    if (!get(range.offset) || !get(range.size) || range.offset > whole ||
                        range.size > whole - range.offset)
                        return;
                    found.emplace(std::move(name), range);
                }
                files = std::move(found);
            }

            bool read(const std::string& name, std::string& out)
            {
                const auto it = files.find(name);
                if (it == files.end())
                    return false;

                out.resize(size_t(it->second.size));
                std::lock_guard lock(mutex);
                in.clear();
                in.seekg(std::streamoff(it->second.offset));
                in.read(out.data(), std::streamsize(out.size()));
                return bool(in);
            }

        private:
            struct Range
            {
                std::uint64_t offset = 0;
                std::uint64_t size = 0;
            };

            template <class T>
            bool get(T& value)
            {
                return bool(in.read(reinterpret_cast<char*>(&value), sizeof(value)));
            }

            std::ifstream in;
            std::unordered_map<std::string, Range> files;
            std::mutex mutex;
        };

        ProgramPack& pack_of(const std::filesystem::path& directory)
        {
            static std::mutex mutex;
            static std::unordered_map<std::string, std::unique_ptr<ProgramPack>> packs;
            const std::string path = program_pack(directory.string());
            std::lock_guard lock(mutex);
            auto& pack = packs[path];
            if (!pack)
                pack = std::make_unique<ProgramPack>(path);
            return *pack;
        }

        bool read_text(const std::filesystem::path& path, std::string& out, std::string* error)
        {
            if (pack_of(path.parent_path()).read(path.filename().string(), out))
                return true;

            std::ifstream in(path, std::ios::binary);
            if (!in)
            {
                if (error)
                    *error = "can't read " + path.string();
                return false;
            }
            std::ostringstream ss;
            ss << in.rdbuf();
            out = ss.str();
            return true;
        }
    }

    void set_precise_math_prefixes(std::vector<std::string> prefixes)
    {
        std::lock_guard lock(precise_mutex);
        precise_prefixes = std::move(prefixes);
    }

    bool requires_precise_math(std::string_view program)
    {
        std::lock_guard lock(precise_mutex);
        for (const std::string& prefix : precise_prefixes)
            if (program.starts_with(prefix))
                return true;
        return false;
    }

    const char* stage_name(Stage s)
    {
        switch (s)
        {
            case Stage::Vertex:
                return "vert";
            case Stage::Fragment:
                return "frag";
            case Stage::Compute:
                return "comp";
        }
        return "vert";
    }

    bool parse_stage(const std::string& name, Stage& out)
    {
        if (name == "vert")
            out = Stage::Vertex;
        else if (name == "frag")
            out = Stage::Fragment;
        else if (name == "comp")
            out = Stage::Compute;
        else
            return false;
        return true;
    }

    std::string stage_file(const std::string& program, Stage s, const char* extension)
    {
        return program + "." + stage_name(s) + "." + extension;
    }

    bool write_program(const Program& p, const std::string& directory, std::string* error, Outputs outputs)
    {
        const std::filesystem::path dir(directory);
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);

        json j;
        j["program"] = p.name;
        j["compute"] = p.compute;
        j["sources"] = p.sources;
        j["stageSources"] = p.stageSources;
        j["localSize"] = p.localSize;
        json stages = json::array();
        for (const StageOutput& s : p.stages)
        {
            const std::string spv = has(outputs, Outputs::Spirv) ? stage_file(p.name, s.stage, "spv") : "";
            const std::string glsl = has(outputs, Outputs::Glsl) ? stage_file(p.name, s.stage, "glsl") : "";
            const std::string msl = has(outputs, Outputs::Msl) ? stage_file(p.name, s.stage, "msl") : "";
            const std::string dksh = has(outputs, Outputs::Dksh) ? stage_file(p.name, s.stage, "dksh") : "";
            std::string bytes(reinterpret_cast<const char*>(s.spirv.data()), s.spirv.size() * sizeof(std::uint32_t));
            if ((!spv.empty() && !write_text(dir / spv, bytes, error)) ||
                (!glsl.empty() && !write_text(dir / glsl, s.glsl, error)) ||
                (!msl.empty() && !write_text(dir / msl, s.msl, error)) ||
                (!dksh.empty() && !write_text(dir / dksh, s.dksh, error)))
                return false;
            stages.push_back({{"stage", stage_name(s.stage)},
                              {"source", s.source},
                              {"spv", spv},
                              {"glsl", glsl},
                              {"msl", msl},
                              {"dksh", dksh},
                              {"mslEntry", s.mslEntry}});
        }
        j["stages"] = stages;

        json inputs = json::array();
        for (const auto& [name, location] : p.vertexInputs)
            inputs.push_back({{"name", name}, {"location", location}});
        j["vertexInputs"] = inputs;

        json resources = json::array();
        for (const Resource& r : p.resources)
        {
            json jr{{"name", r.name}, {"kind", r.kind}, {"set", r.set},      {"binding", r.binding},
                    {"gl", r.gl},     {"msl", r.msl},   {"stages", r.stages}};
            if (r.kind == "uniform_buffer")
            {
                jr["size"] = r.size;
                json members = json::array();
                for (const Member& m : r.members)
                    members.push_back({{"name", m.name}, {"offset", m.offset}, {"size", m.size}, {"type", m.type}});
                jr["members"] = members;
            }
            if (r.kind == "texture")
            {
                jr["dim"] = r.dim;
                jr["combined"] = r.combined;
                jr["mslSampler"] = r.mslSampler;
                json units = json::array();
                for (const GlUnit& u : r.glUnits)
                    units.push_back({{"unit", u.unit}, {"sampler", u.sampler}});
                jr["glUnits"] = units;
            }
            if (r.kind == "storage_image")
            {
                jr["format"] = r.format;
                jr["access"] = r.access;
            }
            resources.push_back(jr);
        }
        j["resources"] = resources;
        return write_text(dir / (p.name + ".json"), j.dump(2), error);
    }

    std::string program_pack(const std::string& directory) { return directory + ".pack"; }

    bool pack_programs(const std::string& directory, std::string* error)
    {
        std::vector<std::filesystem::path> paths;
        std::error_code ec;
        for (const auto& file : std::filesystem::directory_iterator(directory, ec))
            if (file.is_regular_file())
                paths.push_back(file.path());

        if (ec || paths.empty())
        {
            if (error)
                *error = "no programs in " + directory;
            return false;
        }

        // keeps the files of one program next to each other
        std::sort(paths.begin(), paths.end());

        std::string index, data;
        const auto put = [&index](auto value) { index.append(reinterpret_cast<const char*>(&value), sizeof(value)); };
        std::uint64_t offset = 2 * sizeof(std::uint32_t);
        for (const auto& path : paths)
            offset += sizeof(std::uint32_t) + path.filename().string().size() + 2 * sizeof(std::uint64_t);

        put(pack_magic);
        put(std::uint32_t(paths.size()));
        for (const auto& path : paths)
        {
            std::ifstream in(path, std::ios::binary);
            std::ostringstream text;
            text << in.rdbuf();
            const std::string bytes = text.str(), name = path.filename().string();
            put(std::uint32_t(name.size()));
            index += name;
            put(std::uint64_t(offset + data.size()));
            put(std::uint64_t(bytes.size()));
            data += bytes;
        }
        return write_text(program_pack(directory), index + data, error);
    }

    bool read_program(const std::string& directory, const std::string& name, Program& out, std::string* error)
    {
        const std::filesystem::path dir(directory);
        std::string text;
        if (!read_text(dir / (name + ".json"), text, error))
            return false;

        try
        {
            const json j = json::parse(text);
            out = {};
            out.name = j.at("program").get<std::string>();
            out.compute = j.value("compute", false);
            out.sources = j.value("sources", std::vector<std::string>{});
            out.stageSources = j.value("stageSources", std::map<std::string, std::string>{});
            out.localSize = j.value("localSize", std::array<std::uint32_t, 3>{1, 1, 1});
            for (const json& s : j.at("stages"))
            {
                StageOutput so;
                if (!parse_stage(s.at("stage").get<std::string>(), so.stage))
                    throw std::runtime_error("bad stage");
                so.source = s.value("source", "");
                so.mslEntry = s.value("mslEntry", "main0");
                std::string spv;
                const auto read_optional = [&](const char* key, std::string& into)
                {
                    const std::string file = s.value(key, "");
                    return file.empty() || read_text(dir / file, into, error);
                };
                if (!read_optional("glsl", so.glsl) || !read_optional("msl", so.msl) || !read_optional("spv", spv) ||
                    !read_optional("dksh", so.dksh))
                    return false;
                so.spirv.resize(spv.size() / sizeof(std::uint32_t));
                if (!so.spirv.empty())
                    std::memcpy(so.spirv.data(), spv.data(), so.spirv.size() * sizeof(std::uint32_t));
                out.stages.push_back(std::move(so));
            }
            for (const json& v : j.value("vertexInputs", json::array()))
                out.vertexInputs.emplace_back(v.at("name").get<std::string>(), v.at("location").get<std::uint32_t>());
            for (const json& jr : j.at("resources"))
            {
                Resource r;
                r.name = jr.at("name").get<std::string>();
                r.kind = jr.at("kind").get<std::string>();
                r.set = jr.value("set", 0u);
                r.binding = jr.value("binding", 0u);
                r.gl = jr.value("gl", -1);
                r.msl = jr.value("msl", -1);
                r.stages = jr.value("stages", std::vector<std::string>{});
                r.size = jr.value("size", 0u);
                for (const json& m : jr.value("members", json::array()))
                    r.members.push_back({m.at("name").get<std::string>(), m.at("offset").get<std::uint32_t>(),
                                         m.at("size").get<std::uint32_t>(), m.at("type").get<std::string>()});
                r.dim = jr.value("dim", "2d");
                r.combined = jr.value("combined", false);
                r.mslSampler = jr.value("mslSampler", -1);
                for (const json& u : jr.value("glUnits", json::array()))
                    r.glUnits.push_back({u.at("unit").get<int>(), u.value("sampler", "")});
                r.format = jr.value("format", "");
                r.access = jr.value("access", "");
                out.resources.push_back(std::move(r));
            }
        }
        catch (const std::exception& e)
        {
            if (error)
                *error = "bad shader program " + name + ": " + e.what();
            return false;
        }
        return true;
    }
}
