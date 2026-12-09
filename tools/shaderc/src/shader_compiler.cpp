#include "shaderc/shader_compiler.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <glslang/SPIRV/GlslangToSpv.h>
#include <map>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <set>
#include <spirv_cross/spirv_glsl.hpp>
#include <spirv_cross/spirv_msl.hpp>
#include <sstream>
#include <string>
#include <vector>

namespace shaderc
{
    namespace
    {
        const char* image_dim(const spirv_cross::SPIRType::ImageType& image)
        {
            if (image.dim == spv::DimCube)
                return "cube";
            return image.arrayed ? "2darray" : "2d";
        }

        constexpr int msl_max_buffers = 28;
        constexpr int msl_max_samplers = 16;
        constexpr int msl_max_textures = 96;

        std::string read_file(const std::filesystem::path& p, bool& ok)
        {
            std::ifstream in(p, std::ios::binary);
            ok = bool(in);
            std::ostringstream ss;
            ss << in.rdbuf();
            return ss.str();
        }

        std::string normal(const std::filesystem::path& p)
        {
            std::error_code ec;
            const std::filesystem::path c = std::filesystem::weakly_canonical(p, ec);
            return (ec ? p : c).generic_string();
        }

        EShLanguage language(Stage s)
        {
            switch (s)
            {
                case Stage::Vertex:
                    return EShLangVertex;
                case Stage::Fragment:
                    return EShLangFragment;
                case Stage::Compute:
                    return EShLangCompute;
            }
            return EShLangVertex;
        }

        spv::ExecutionModel model(Stage s)
        {
            switch (s)
            {
                case Stage::Vertex:
                    return spv::ExecutionModelVertex;
                case Stage::Fragment:
                    return spv::ExecutionModelFragment;
                case Stage::Compute:
                    return spv::ExecutionModelGLCompute;
            }
            return spv::ExecutionModelVertex;
        }

        class Includer final : public glslang::TShader::Includer
        {
        public:
            explicit Includer(std::vector<std::string> dirs) : searchDirs(std::move(dirs)) {}

            IncludeResult* includeLocal(const char* header, const char* includer, size_t) override
            {
                const std::filesystem::path base = std::filesystem::path(includer ? includer : "").parent_path();
                if (IncludeResult* r = load(base / header))
                    return r;
                return includeSystem(header, includer, 0);
            }

            IncludeResult* includeSystem(const char* header, const char*, size_t) override
            {
                for (const std::string& d : searchDirs)
                    if (IncludeResult* r = load(std::filesystem::path(d) / header))
                        return r;
                return nullptr;
            }

            void releaseInclude(IncludeResult* r) override
            {
                if (!r)
                    return;
                delete static_cast<std::string*>(r->userData);
                delete r;
            }

            std::set<std::string> files;

        private:
            IncludeResult* load(const std::filesystem::path& p)
            {
                bool ok = false;
                auto* text = new std::string(read_file(p, ok));
                if (!ok)
                {
                    delete text;
                    return nullptr;
                }
                const std::string name = normal(p);
                files.insert(name);
                return new IncludeResult(name, text->data(), text->size(), text);
            }

            std::vector<std::string> searchDirs;
        };

        std::string with_include_extension(const std::string& src)
        {
            if (src.find("#include") == std::string::npos)
                return src;
            std::istringstream in(src);
            std::ostringstream out;
            std::string line;
            int number = 0;
            bool inserted = false;
            while (std::getline(in, line))
            {
                ++number;
                out << line << '\n';
                if (!inserted && line.find("#version") != std::string::npos)
                {
                    out << "#extension GL_GOOGLE_include_directive : require\n#line " << (number + 1) << '\n';
                    inserted = true;
                }
            }
            return out.str();
        }

        std::string type_name(const spirv_cross::SPIRType& t)
        {
            std::string base;
            switch (t.basetype)
            {
                case spirv_cross::SPIRType::Float:
                    base = t.columns == 4 && t.vecsize == 4 ? "mat4" : t.vecsize == 1 ? "float" : "vec";
                    break;
                case spirv_cross::SPIRType::Int:
                    base = t.vecsize == 1 ? "int" : "ivec";
                    break;
                case spirv_cross::SPIRType::UInt:
                    base = t.vecsize == 1 ? "uint" : "uvec";
                    break;
                case spirv_cross::SPIRType::Boolean:
                    base = t.vecsize == 1 ? "bool" : "bvec";
                    break;
                default:
                    return "unknown";
            }
            if (base.back() == 'c')
                base += std::to_string(t.vecsize);
            return base;
        }

        std::uint32_t scalar_size(const spirv_cross::SPIRType& t)
        {
            return (t.columns == 4 && t.vecsize == 4) ? 64u : 4u * t.vecsize;
        }

        std::string image_format(spv::ImageFormat f)
        {
            switch (f)
            {
                case spv::ImageFormatR32ui:
                    return "r32ui";
                case spv::ImageFormatR32f:
                    return "r32f";
                case spv::ImageFormatRg8:
                    return "rg8";
                case spv::ImageFormatRgba8:
                    return "rgba8";
                case spv::ImageFormatRgba16f:
                    return "rgba16f";
                case spv::ImageFormatRgba32f:
                    return "rgba32f";
                default:
                    return "unknown";
            }
        }

        struct Seen
        {
            Stage stage;
            spirv_cross::ID id;
            std::string name;
            std::string kind;
        };

        void collect(spirv_cross::Compiler& c, Stage stage, std::vector<Seen>& out)
        {
            const spirv_cross::ShaderResources res = c.get_shader_resources();
            for (const auto& r : res.uniform_buffers)
                out.push_back({stage, r.id, c.get_name(r.base_type_id), "uniform_buffer"});
            for (const auto& r : res.storage_buffers)
                out.push_back({stage, r.id, c.get_name(r.base_type_id), "storage_buffer"});
            for (const auto& r : res.sampled_images)
                out.push_back({stage, r.id, c.get_name(r.id), "combined"});
            for (const auto& r : res.separate_images)
                out.push_back({stage, r.id, c.get_name(r.id), "texture"});
            for (const auto& r : res.separate_samplers)
                out.push_back({stage, r.id, c.get_name(r.id), "sampler"});
            for (const auto& r : res.storage_images)
                out.push_back({stage, r.id, c.get_name(r.id), "storage_image"});
        }

        void patch_bindings(std::vector<std::uint32_t>& words,
                            const std::map<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>>& ids)
        {
            for (size_t i = 5; i < words.size();)
            {
                const std::uint32_t op = words[i] & 0xFFFF;
                const std::uint32_t len = words[i] >> 16;
                if (len == 0)
                    break;
                if (op == 71 && len >= 4)
                {
                    const auto it = ids.find(words[i + 1]);
                    if (it != ids.end())
                    {
                        if (words[i + 2] == spv::DecorationDescriptorSet)
                            words[i + 3] = it->second.first;
                        else if (words[i + 2] == spv::DecorationBinding)
                            words[i + 3] = it->second.second;
                    }
                }
                i += len;
            }
        }

        void patch_locations(std::vector<std::uint32_t>& words, const std::map<std::uint32_t, std::uint32_t>& ids)
        {
            for (size_t i = 5; i < words.size();)
            {
                const std::uint32_t op = words[i] & 0xFFFF;
                const std::uint32_t len = words[i] >> 16;
                if (len == 0)
                    break;
                if (op == 71 && len >= 4 && words[i + 2] == spv::DecorationLocation)
                    if (const auto it = ids.find(words[i + 1]); it != ids.end())
                        words[i + 3] = it->second;
                i += len;
            }
        }

        void match_varyings(std::map<Stage, std::vector<std::uint32_t>>& words)
        {
            if (!words.contains(Stage::Vertex) || !words.contains(Stage::Fragment))
                return;
            spirv_cross::Compiler vs(words[Stage::Vertex]);
            std::map<std::string, std::uint32_t> outputs;
            for (const auto& o : vs.get_shader_resources().stage_outputs)
                outputs[vs.get_name(o.id)] = vs.get_decoration(o.id, spv::DecorationLocation);

            spirv_cross::Compiler fs(words[Stage::Fragment]);
            std::map<std::uint32_t, std::uint32_t> ids;
            for (const auto& in : fs.get_shader_resources().stage_inputs)
            {
                const std::string name = fs.get_name(in.id);
                const auto it = outputs.find(name);
                if (it == outputs.end())
                    throw std::runtime_error("fragment input '" + name + "' has no matching vertex output");
                ids[in.id] = it->second;
            }
            patch_locations(words[Stage::Fragment], ids);
        }

        void init_glslang()
        {
            static std::once_flag once;
            std::call_once(once, [] { glslang::InitializeProcess(); });
        }
    }

    bool read_manifest(const std::string& manifestPath, const std::string& sourceDir, std::vector<ProgramSpec>& out,
                       std::string& error)
    {
        return read_manifest(manifestPath, std::vector<std::string>{sourceDir}, out, error);
    }

    bool read_manifest(const std::string& manifestPath, const std::vector<std::string>& sourceDirs,
                       std::vector<ProgramSpec>& out, std::string& error)
    {
        bool ok = false;
        const std::string text = read_file(manifestPath, ok);
        if (!ok)
        {
            error = "can't read " + manifestPath;
            return false;
        }
        try
        {
            const nlohmann::json j = nlohmann::json::parse(text);
            for (const auto& [name, stages] : j.at("programs").items())
            {
                ProgramSpec spec;
                spec.name = name;
                for (const auto& [stage, file] : stages.items())
                {
                    Stage s;
                    if (!parse_stage(stage, s))
                    {
                        error = "program " + name + " has an unknown stage '" + stage + "'";
                        return false;
                    }
                    const std::string relative = file.get<std::string>();
                    std::filesystem::path found = std::filesystem::path(sourceDirs.empty() ? "" : sourceDirs.front()) / relative;
                    for (const std::string& dir : sourceDirs)
                    {
                        const std::filesystem::path candidate = std::filesystem::path(dir) / relative;
                        if (std::filesystem::exists(candidate))
                        {
                            found = candidate;
                            break;
                        }
                    }
                    spec.stages[s] = normal(found);
                }
                out.push_back(std::move(spec));
            }
        }
        catch (const std::exception& e)
        {
            error = manifestPath + ": " + e.what();
            return false;
        }
        return true;
    }

    ProgramSpec spec_from_program(const Program& p)
    {
        ProgramSpec spec;
        spec.name = p.name;
        for (const auto& [stage, file] : p.stageSources)
        {
            Stage s;
            if (parse_stage(stage, s))
                spec.stages[s] = file;
        }
        return spec;
    }

    bool compile_program(const ProgramSpec& spec, const std::vector<std::string>& includeDirs, Program& out,
                         std::string& log)
    {
        init_glslang();
        out = {};
        out.name = spec.name;
        if (spec.stages.empty())
        {
            log = spec.name + ": no stages";
            return false;
        }
        const bool compute = spec.stages.contains(Stage::Compute);
        if (compute && spec.stages.size() != 1)
        {
            log = spec.name + ": compute programs can't have other stages";
            return false;
        }
        out.compute = compute;

        std::vector<std::string> dirs = includeDirs;
        for (const auto& [stage, file] : spec.stages)
            if (!spec.texts.contains(stage))
                dirs.push_back(std::filesystem::path(file).parent_path().generic_string());
        Includer includer(dirs);

        std::vector<std::unique_ptr<glslang::TShader>> shaders;
        std::vector<std::string> texts;
        std::vector<std::string> names;
        texts.reserve(spec.stages.size());
        names.reserve(spec.stages.size());
        glslang::TProgram program;
        const EShMessages messages = EShMessages(EShMsgSpvRules | EShMsgVulkanRules);
        std::set<std::string> sources;

        for (const auto& [stage, file] : spec.stages)
        {
            bool ok = false;
            const auto memory = spec.texts.find(stage);
            const bool inMemory = memory != spec.texts.end();
            const std::string src = inMemory ? memory->second : read_file(file, ok);
            if (!inMemory && !ok)
            {
                log = "can't read " + file;
                return false;
            }
            if (!inMemory)
            {
                sources.insert(normal(file));
                out.stageSources[stage_name(stage)] = normal(file);
            }
            texts.push_back(with_include_extension(src));
            names.push_back(normal(file));

            auto shader = std::make_unique<glslang::TShader>(language(stage));
            const char* text = texts.back().c_str();
            const char* name = names.back().c_str();
            shader->setStringsWithLengthsAndNames(&text, nullptr, &name, 1);
            shader->setEnvInput(glslang::EShSourceGlsl, language(stage), glslang::EShClientVulkan, 100);
            shader->setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_0);
            shader->setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_0);
            shader->setAutoMapBindings(true);
            shader->setAutoMapLocations(true);
            shader->setEntryPoint("main");
            if (!shader->parse(GetDefaultResources(), 450, false, messages, includer))
            {
                log = std::string(shader->getInfoLog()) + shader->getInfoDebugLog();
                return false;
            }
            program.addShader(shader.get());
            shaders.push_back(std::move(shader));
        }

        if (!program.link(messages) || !program.mapIO())
        {
            log = std::string(program.getInfoLog()) + program.getInfoDebugLog();
            return false;
        }

        for (const std::string& f : includer.files)
            sources.insert(f);
        out.sources.assign(sources.begin(), sources.end());

        std::map<Stage, std::vector<std::uint32_t>> words;
        for (const auto& [stage, file] : spec.stages)
        {
            glslang::SpvOptions options;
            options.generateDebugInfo = false;
            options.disableOptimizer = true;
            std::vector<unsigned int> spirv;
            glslang::GlslangToSpv(*program.getIntermediate(language(stage)), spirv, &options);
            words[stage].assign(spirv.begin(), spirv.end());
        }

        try
        {
            match_varyings(words);
            std::vector<Seen> seen;
            for (auto& [stage, w] : words)
            {
                spirv_cross::Compiler c(w);
                collect(c, stage, seen);
            }

            std::map<std::string, size_t> index;
            const auto resource = [&](const std::string& name, const std::string& kind) -> Resource&
            {
                const std::string k = kind == "combined" ? "texture" : kind;
                if (auto it = index.find(name); it != index.end())
                {
                    if (out.resources[it->second].kind != k)
                        throw std::runtime_error("'" + name + "' is declared as two different kinds of resource");
                    return out.resources[it->second];
                }
                Resource r;
                r.name = name;
                r.kind = k;
                r.combined = kind == "combined";
                index[name] = out.resources.size();
                out.resources.push_back(std::move(r));
                return out.resources.back();
            };

            for (const Seen& s : seen)
            {
                Resource& r = resource(s.name, s.kind);
                if (std::find(r.stages.begin(), r.stages.end(), stage_name(s.stage)) == r.stages.end())
                    r.stages.push_back(stage_name(s.stage));
            }

            const std::map<std::string, std::pair<std::uint32_t, std::uint32_t>> fixed = {
                {"Camera", {0, 0}}, {"Scene", {0, 1}},     {"Joints", {0, 2}}, {"Material", {1, 0}},
                {"Object", {2, 0}}, {"Instances", {2, 1}}, {"Params", {2, 2}}};
            std::uint32_t nextMaterial = 1, nextOther = 0;
            const std::map<std::string, int> glBlocks = {
                {"Material", 0}, {"Camera", 1}, {"Object", 2}, {"Params", 3}, {"Scene", 5}};
            const std::map<std::string, int> glStorage = {{"Joints", 3}, {"Instances", 4}};
            int nextGlBlock = 6, nextGlStorage = 5, nextGlImage = 0, nextGlUnit = 0;
            int nextMslBuffer = 0, nextMslTexture = 0, nextMslSampler = 0;

            for (Resource& r : out.resources)
            {
                if (auto f = fixed.find(r.name); f != fixed.end())
                {
                    r.set = f->second.first;
                    r.binding = f->second.second;
                }
                else if (r.kind == "texture" || r.kind == "sampler")
                {
                    r.set = 1;
                    r.binding = nextMaterial++;
                }
                else
                {
                    r.set = 3;
                    r.binding = nextOther++;
                }

                if (r.kind == "uniform_buffer")
                {
                    const auto g = glBlocks.find(r.name);
                    r.gl = g != glBlocks.end() ? g->second : nextGlBlock++;
                    r.msl = nextMslBuffer++;
                }
                else if (r.kind == "storage_buffer")
                {
                    const auto g = glStorage.find(r.name);
                    r.gl = g != glStorage.end() ? g->second : nextGlStorage++;
                    r.msl = nextMslBuffer++;
                }
                else if (r.kind == "storage_image")
                {
                    r.gl = nextGlImage++;
                    r.msl = nextMslTexture++;
                }
                else if (r.kind == "texture")
                {
                    r.msl = nextMslTexture++;
                    if (r.combined)
                    {
                        r.mslSampler = nextMslSampler++;
                        r.glUnits.push_back({nextGlUnit++, ""});
                        r.gl = r.glUnits.back().unit;
                    }
                }
                else if (r.kind == "sampler")
                    r.msl = nextMslSampler++;
            }
            if (nextMslBuffer > msl_max_buffers)
                throw std::runtime_error("uses more than 28 buffers, which is the Metal limit with the reserved slots");
            if (nextMslSampler > msl_max_samplers)
                throw std::runtime_error("uses " + std::to_string(nextMslSampler) +
                                         " samplers; Metal allows 16 per stage. Use separate texture2D "
                                         "declarations with shared named samplers");
            if (nextMslTexture > msl_max_textures)
                throw std::runtime_error("uses more than 96 textures");

            for (auto& [stage, w] : words)
            {
                std::map<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>> ids;
                for (const Seen& s : seen)
                    if (s.stage == stage)
                    {
                        const Resource& r = out.resources[index.at(s.name)];
                        ids[s.id] = {r.set, r.binding};
                    }
                patch_bindings(w, ids);
            }

            std::map<std::string, int> pairUnits;
            for (auto& [stage, w] : words)
            {
                StageOutput so;
                so.stage = stage;
                so.source = out.stageSources[stage_name(stage)];
                so.spirv = w;

                spirv_cross::CompilerGLSL glsl(w);
                spirv_cross::CompilerGLSL::Options go;
                go.version = 450;
                go.es = false;
                go.vulkan_semantics = false;
                go.vertex.support_nonzero_base_instance = false;
                glsl.set_common_options(go);
                glsl.build_combined_image_samplers();

                const spirv_cross::ShaderResources res = glsl.get_shader_resources();
                const auto bind = [&](spirv_cross::ID id, int slot)
                {
                    glsl.unset_decoration(id, spv::DecorationDescriptorSet);
                    glsl.set_decoration(id, spv::DecorationBinding, std::uint32_t(slot));
                };
                for (const auto& r : res.uniform_buffers)
                    bind(r.id, out.resources[index.at(glsl.get_name(r.base_type_id))].gl);
                for (const auto& r : res.storage_buffers)
                    bind(r.id, out.resources[index.at(glsl.get_name(r.base_type_id))].gl);
                for (const auto& r : res.storage_images)
                    bind(r.id, out.resources[index.at(glsl.get_name(r.id))].gl);
                for (const auto& r : res.sampled_images)
                    if (auto it = index.find(glsl.get_name(r.id)); it != index.end())
                        bind(r.id, out.resources[it->second].gl);
                for (const auto& c : glsl.get_combined_image_samplers())
                {
                    const std::string tex = glsl.get_name(c.image_id);
                    const std::string smp = glsl.get_name(c.sampler_id);
                    const std::string key = tex + "|" + smp;
                    auto [it, added] = pairUnits.try_emplace(key, nextGlUnit);
                    if (added)
                    {
                        ++nextGlUnit;
                        out.resources[index.at(tex)].glUnits.push_back({it->second, smp});
                    }
                    glsl.set_name(c.combined_id, tex + "_" + smp);
                    bind(c.combined_id, it->second);
                }
                so.glsl = glsl.compile();

                spirv_cross::CompilerMSL msl(w);
                spirv_cross::CompilerMSL::Options mo;
                mo.platform = spirv_cross::CompilerMSL::Options::macOS;
                mo.set_msl_version(2, 3);
                mo.pad_fragment_output_components = true;
                mo.buffer_size_buffer_index = 28;
                msl.set_msl_options(mo);
                spirv_cross::CompilerGLSL::Options co = msl.get_common_options();
                co.vertex.flip_vert_y = true;
                co.vertex.fixup_clipspace = true;
                msl.set_common_options(co);
                for (const Resource& r : out.resources)
                {
                    spirv_cross::MSLResourceBinding b;
                    b.stage = model(stage);
                    b.desc_set = r.set;
                    b.binding = r.binding;
                    if (r.kind == "uniform_buffer" || r.kind == "storage_buffer")
                        b.msl_buffer = std::uint32_t(r.msl);
                    else if (r.kind == "texture" || r.kind == "storage_image")
                    {
                        b.msl_texture = std::uint32_t(r.msl);
                        if (r.combined)
                            b.msl_sampler = std::uint32_t(r.mslSampler);
                    }
                    else if (r.kind == "sampler")
                        b.msl_sampler = std::uint32_t(r.msl);
                    msl.add_msl_resource_binding(b);
                }
                so.msl = msl.compile();
                so.mslEntry = msl.get_cleansed_entry_point_name("main", model(stage));

                if (stage == Stage::Vertex)
                    for (const auto& in : msl.get_shader_resources().stage_inputs)
                        out.vertexInputs.emplace_back(msl.get_name(in.id),
                                                      msl.get_decoration(in.id, spv::DecorationLocation));
                if (stage == Stage::Compute)
                    for (std::uint32_t i = 0; i < 3; ++i)
                        out.localSize[i] = msl.get_execution_mode_argument(spv::ExecutionModeLocalSize, i);

                for (const auto& r : res.uniform_buffers)
                {
                    Resource& dst = out.resources[index.at(glsl.get_name(r.base_type_id))];
                    if (!dst.members.empty())
                        continue;
                    const spirv_cross::SPIRType& type = glsl.get_type(r.base_type_id);
                    dst.size = std::uint32_t(glsl.get_declared_struct_size(type));
                    for (std::uint32_t m = 0; m < type.member_types.size(); ++m)
                    {
                        const spirv_cross::SPIRType& mt = glsl.get_type(type.member_types[m]);
                        Member member;
                        member.name = glsl.get_member_name(r.base_type_id, m);
                        member.offset = glsl.type_struct_member_offset(type, m);
                        member.type = type_name(mt);
                        member.size = mt.array.empty() ? std::uint32_t(glsl.get_declared_struct_member_size(type, m))
                                                       : scalar_size(mt);
                        if (!mt.array.empty())
                            member.name += "[0]";
                        if (mt.basetype != spirv_cross::SPIRType::Struct)
                            dst.members.push_back(std::move(member));
                    }
                }
                for (const auto& r : res.storage_images)
                {
                    Resource& dst = out.resources[index.at(glsl.get_name(r.id))];
                    const spirv_cross::SPIRType& type = glsl.get_type(r.type_id);
                    dst.format = image_format(type.image.format);
                    const auto flags = glsl.get_decoration_bitset(r.id);
                    const bool noRead = flags.get(spv::DecorationNonReadable);
                    const bool noWrite = flags.get(spv::DecorationNonWritable);
                    dst.access = noRead ? "write" : noWrite ? "read" : "read_write";
                }
                const auto& combined = glsl.get_combined_image_samplers();
                for (const auto& r : glsl.get_shader_resources().sampled_images)
                {
                    const bool generated = std::any_of(combined.begin(), combined.end(),
                                                       [&](const auto& c) { return c.combined_id == r.id; });
                    if (generated)
                        continue;
                    if (auto it = index.find(glsl.get_name(r.id)); it != index.end())
                        out.resources[it->second].dim =
                            image_dim(glsl.get_type(r.type_id).image);
                }
                for (const auto& r : res.separate_images)
                    out.resources[index.at(glsl.get_name(r.id))].dim =
                        image_dim(glsl.get_type(r.type_id).image);

                out.stages.push_back(std::move(so));
            }
        }
        catch (const std::exception& e)
        {
            log = spec.name + ": " + e.what();
            return false;
        }
        return true;
    }
}
