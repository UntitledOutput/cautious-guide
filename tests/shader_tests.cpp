#include "graphics/rhi/rhi_device.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <memory>
#include <shaderc/shader_compiler.hpp>
#include <shaderc/shader_program.hpp>
#include <string>
#include <vector>

using namespace graphics;

namespace
{
    std::vector<std::string> program_names()
    {
        std::vector<std::string> names;
        for (const auto& e : std::filesystem::directory_iterator(GAMBIT_TEST_SHADER_DIR))
            if (e.path().extension() == ".json")
                names.push_back(e.path().stem().string());
        std::sort(names.begin(), names.end());
        return names;
    }

    shaderc::Program load(const std::string& name)
    {
        shaderc::Program p;
        std::string error;
        REQUIRE_MESSAGE(shaderc::read_program(GAMBIT_TEST_SHADER_DIR, name, p, &error), error);
        return p;
    }

    const shaderc::Resource* find(const shaderc::Program& p, const std::string& name)
    {
        for (const shaderc::Resource& r : p.resources)
            if (r.name == name)
                return &r;
        return nullptr;
    }

    void write(const std::filesystem::path& p, const std::string& text) { std::ofstream(p) << text; }
}

TEST_CASE("shaders: every program was compiled")
{
    const std::vector<std::string> names = program_names();
    CHECK(names.size() == 16);
    for (const std::string& n : names)
    {
        const shaderc::Program p = load(n);
        CHECK(!p.stages.empty());
        for (const shaderc::StageOutput& s : p.stages)
        {
            CHECK_MESSAGE(!s.glsl.empty(), n);
            CHECK_MESSAGE(!s.msl.empty(), n);
            CHECK_MESSAGE(!s.spirv.empty(), n);
            CHECK_MESSAGE(s.spirv[0] == 0x07230203u, n);
        }
    }
}

TEST_CASE("shaders: generated MSL compiles with Metal")
{
    if (!rhi::Device::available(rhi::Backend::Metal))
        return;
    rhi::DeviceDesc d;
    d.backend = rhi::Backend::Metal;
    d.headless = true;
    if (const char* gpu = std::getenv("GAMBIT_TEST_GPU"))
        d.gpuPreference = std::atoi(gpu);
    auto dev = rhi::Device::create(d);
    for (const std::string& n : program_names())
    {
        const shaderc::Program p = load(n);
        rhi::ShaderDesc desc;
        desc.kind = rhi::ShaderCodeKind::Msl;
        desc.label = p.name.c_str();
        for (const shaderc::StageOutput& s : p.stages)
            desc.stages.push_back({s.stage == shaderc::Stage::Vertex     ? rhi::ShaderStage::Vertex
                                   : s.stage == shaderc::Stage::Fragment ? rhi::ShaderStage::Fragment
                                                                         : rhi::ShaderStage::Compute,
                                   s.msl, s.mslEntry});
        rhi::ShaderReflection reflection;
        rhi::ShaderId id;
        CHECK_NOTHROW_MESSAGE(id = dev->create_shader(desc, reflection), n);
        CHECK_MESSAGE(bool(id), n);
        dev->destroy(id);
    }
}

TEST_CASE("shaders: reflection follows the binding scheme")
{
    const shaderc::Program basic = load("basic");
    REQUIRE(find(basic, "Material"));
    CHECK(find(basic, "Material")->gl == 0);
    CHECK(find(basic, "Material")->set == 1);
    CHECK(find(basic, "Camera")->gl == 1);
    CHECK(find(basic, "Object")->gl == 2);
    CHECK(find(basic, "Scene")->gl == 5);
    CHECK(find(basic, "Joints")->gl == 3);
    CHECK(find(basic, "Material")->size > 0);
    CHECK(!find(basic, "Material")->members.empty());

    int samplers = 0;
    for (const shaderc::Resource& r : basic.resources)
        if (r.kind == "sampler" || (r.kind == "texture" && r.combined))
            ++samplers;
    CHECK(samplers <= 16);
    REQUIRE(find(basic, "_a0"));
    CHECK(find(basic, "_a0")->glUnits.size() == 1);
    CHECK(find(basic, "_a0")->glUnits[0].sampler == "sRepeat");
    CHECK(find(basic, "envCube")->dim == "cube");
    CHECK(find(basic, "colorBuffer")->glUnits[0].sampler == "sClamp");

    const shaderc::Program splat = load("paint_splat");
    CHECK(splat.compute);
    CHECK(splat.localSize[0] == 8);
    CHECK(splat.localSize[1] == 8);
    REQUIRE(find(splat, "paintTex"));
    CHECK(find(splat, "paintTex")->format == "r32ui");
    CHECK(find(splat, "paintTex")->access == "read_write");
    CHECK(find(splat, "Params")->gl == 3);
    CHECK(find(splat, "Splats")->gl >= 5);

    const shaderc::Program ui = load("ui");
    REQUIRE(find(ui, "Params"));
    CHECK(find(ui, "Params")->stages.size() == 2);
    CHECK(find(ui, "uTexture0")->combined);

    const shaderc::Program shadow = load("shadow");
    CHECK(shadow.stages.size() == 1);
}

TEST_CASE("shaders: includes are tracked and errors are reported")
{
    const auto dir = std::filesystem::temp_directory_path() / "gambit_shaderc_test";
    std::filesystem::create_directories(dir / "include");
    write(dir / "include" / "common.glsl", "float half_of(float x) { return x * 0.5; }\n");
    write(dir / "test.comp", "#version 450\n#include \"include/common.glsl\"\nlayout(local_size_x = 4) in;\n"
                             "layout(std430) buffer Data { float values[]; };\n"
                             "void main() { values[gl_GlobalInvocationID.x] = half_of(1.0); }\n");

    shaderc::ProgramSpec spec;
    spec.name = "test";
    spec.stages[shaderc::Stage::Compute] = (dir / "test.comp").string();
    shaderc::Program p;
    std::string log;
    REQUIRE_MESSAGE(shaderc::compile_program(spec, {}, p, log), log);
    CHECK(p.localSize[0] == 4);
    const bool tracked = std::any_of(p.sources.begin(), p.sources.end(),
                                     [](const std::string& s) { return s.find("common.glsl") != std::string::npos; });
    CHECK(tracked);

    write(dir / "test.comp", "#version 450\nlayout(local_size_x = 4) in;\nvoid main() { undefined_call(); }\n");
    shaderc::Program broken;
    CHECK_FALSE(shaderc::compile_program(spec, {}, broken, log));
    CHECK(log.find("undefined_call") != std::string::npos);

    std::filesystem::remove_all(dir);
}

TEST_CASE("shaders: generated GLSL compiles and links as OpenGL 4.5")
{
    glslang::InitializeProcess();
    for (const std::string& n : program_names())
    {
        const shaderc::Program p = load(n);
        std::vector<std::unique_ptr<glslang::TShader>> stages;
        glslang::TProgram program;
        bool parsed = true;
        for (const shaderc::StageOutput& s : p.stages)
        {
            const EShLanguage lang = s.stage == shaderc::Stage::Vertex     ? EShLangVertex
                                     : s.stage == shaderc::Stage::Fragment ? EShLangFragment
                                                                           : EShLangCompute;
            auto shader = std::make_unique<glslang::TShader>(lang);
            const char* text = s.glsl.c_str();
            shader->setStrings(&text, 1);
            shader->setEnvInput(glslang::EShSourceGlsl, lang, glslang::EShClientOpenGL, 450);
            shader->setEnvClient(glslang::EShClientOpenGL, glslang::EShTargetOpenGL_450);
            shader->setEnvTarget(glslang::EShTargetNone, glslang::EShTargetSpv_1_0);
            const bool ok = shader->parse(GetDefaultResources(), 450, ECoreProfile, false, false, EShMsgDefault);
            CHECK_MESSAGE(ok, n, " ", shaderc::stage_name(s.stage), ": ", shader->getInfoLog());
            parsed &= ok;
            program.addShader(shader.get());
            stages.push_back(std::move(shader));
        }
        if (parsed)
            CHECK_MESSAGE(program.link(EShMsgDefault), n, ": ", program.getInfoLog());
    }
}
