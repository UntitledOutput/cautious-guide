#include "graphics/gl/gl_shader_builder.hpp"

#include "io/logger.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <format>
#include <fstream>
#include <random>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>

#ifndef GL_COMPLETION_STATUS_KHR
#define GL_COMPLETION_STATUS_KHR 0x91B1
#endif

namespace fs = std::filesystem;

namespace graphics::gl
{
    namespace
    {
        constexpr u32 file_magic = 0x42504C47;
        constexpr u32 file_version = 1;
        constexpr u64 hash_seed_a = 0xCBF29CE484222325ull;
        constexpr u64 hash_seed_b = 0x9E3779B97F4A7C15ull;
        constexpr u64 hash_prime = 0x100000001B3ull;
        constexpr GLuint all_threads = 0xFFFFFFFFu;
        constexpr std::chrono::milliseconds stalled_patience{250};

        struct FileHeader
        {
            u32 magic = file_magic;
            u32 version = file_version;
            u32 format = 0;
            u32 size = 0;
            u64 checksum = 0;
        };

        u64 hash_bytes(u64 h, const void* data, size_t size)
        {
            const auto* p = static_cast<const unsigned char*>(data);
            for (size_t i = 0; i < size; ++i)
                h = (h ^ p[i]) * hash_prime;
            return h;
        }

        class Timer
        {
        public:
            explicit Timer(float& total) : total(total) {}

            ~Timer() { total += std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count(); }

        private:
            float& total;
            std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
        };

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

        std::string gl_string(GLenum name)
        {
            const GLubyte* s = glGetString(name);
            return s ? reinterpret_cast<const char*>(s) : "";
        }
    }

    ShaderBuilder::ShaderBuilder(fs::path path, bool parallel, MaxThreadsProc maxThreads)
        : folder(std::move(path))
        , parallel(parallel)
    {
        parallelSlots = std::clamp(std::thread::hardware_concurrency(), 4u, 16u);
        if (parallel && maxThreads)
            maxThreads(all_threads);
        for (const GLenum name : {GL_VENDOR, GL_RENDERER, GL_VERSION})
            driver += gl_string(name) + '\n';

        GLint formats = 0;
        glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &formats);
        if (formats <= 0)
            folder.clear();
        if (!folder.empty())
        {
            std::error_code ec;
            fs::create_directories(folder, ec);
            if (ec)
            {
                LOG(Warn) << "[opengl] compiled programs won't be saved: " << ec.message();
                folder.clear();
            }
        }
        LOG(Info) << "[opengl] saved programs " << (folder.empty() ? "off" : "on") << ", compiling "
                  << (parallel ? "in parallel" : "one at a time");
    }

    ShaderBuilder::~ShaderBuilder()
    {
        for (auto& [key, build] : builds)
        {
            for (const auto& [stage, type] : build.stages)
                glDeleteShader(stage);
            glDeleteProgram(build.program);
        }
    }

    std::string ShaderBuilder::key_of(const rhi::ShaderDesc& desc) const
    {
        u64 a = hash_bytes(hash_seed_a, driver.data(), driver.size());
        u64 b = hash_bytes(hash_seed_b, driver.data(), driver.size());
        for (const rhi::ShaderStageCode& s : desc.stages)
        {
            const u64 head[] = {u64(s.stage), u64(s.code.size())};
            for (u64* h : {&a, &b})
                *h = hash_bytes(hash_bytes(*h, head, sizeof(head)), s.code.data(), s.code.size());
        }
        return std::format("{:016x}{:016x}", a, b);
    }

    fs::path ShaderBuilder::file_of(const std::string& key) const { return folder / (key + ".glprog"); }

    GLuint ShaderBuilder::load(const std::string& key)
    {
        if (folder.empty())
            return 0;
        const fs::path file = file_of(key);
        std::ifstream in(file, std::ios::binary | std::ios::ate);
        if (!in)
            return 0;
        const std::streamoff length = in.tellg();
        in.seekg(0);

        GLuint program = 0;
        FileHeader header;
        if (length > std::streamoff(sizeof(header)) && in.read(reinterpret_cast<char*>(&header), sizeof(header)) &&
            header.magic == file_magic && header.version == file_version &&
            std::streamoff(header.size) == length - std::streamoff(sizeof(header)))
        {
            std::vector<char> data(header.size);
            if (in.read(data.data(), std::streamsize(data.size())) &&
                hash_bytes(hash_seed_a, data.data(), data.size()) == header.checksum)
            {
                program = glCreateProgram();
                glProgramBinary(program, header.format, data.data(), GLsizei(data.size()));
                GLint ok = 0;
                glGetProgramiv(program, GL_LINK_STATUS, &ok);
                if (!ok)
                {
                    glDeleteProgram(program);
                    program = 0;
                    glGetError();
                }
            }
        }
        in.close();
        if (!program)
        {
            LOG(Warn) << "[opengl] a saved program can't be used, compiling it again";
            std::error_code ec;
            fs::remove(file, ec);
        }
        return program;
    }

    void ShaderBuilder::save(const std::string& key, GLuint program) const
    {
        if (folder.empty())
            return;
        GLint length = 0;
        glGetProgramiv(program, GL_PROGRAM_BINARY_LENGTH, &length);
        if (length <= 0)
            return;
        std::vector<char> data(static_cast<size_t>(length));
        GLsizei written = 0;
        GLenum format = 0;
        glGetProgramBinary(program, length, &written, &format, data.data());
        if (written <= 0)
            return;

        FileHeader header;
        header.format = format;
        header.size = u32(written);
        header.checksum = hash_bytes(hash_seed_a, data.data(), size_t(written));
        static const u32 process = std::random_device{}();
        const fs::path file = file_of(key);
        const fs::path temporary = folder / std::format("{}.{:08x}.tmp", key, process);
        std::error_code ec;
        bool ok = false;
        {
            std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(&header), sizeof(header));
            out.write(data.data(), written);
            out.close();
            ok = !out.fail();
        }
        if (ok)
            fs::rename(temporary, file, ec);
        if (!ok || ec)
            fs::remove(temporary, ec);
    }

    ShaderBuilder::Build ShaderBuilder::start(const rhi::ShaderDesc& desc, const std::string& key)
    {
        if (desc.kind != rhi::ShaderCodeKind::GlslSource && desc.kind != rhi::ShaderCodeKind::Glsl)
            throw std::runtime_error("[shader] the OpenGL backend only takes GLSL");
        Build build;
        build.program = load(key);
        if (build.program)
        {
            build.cached = true;
            return build;
        }
        build.program = glCreateProgram();
        if (!folder.empty())
            glProgramParameteri(build.program, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
        for (const rhi::ShaderStageCode& s : desc.stages)
        {
            const GLenum type = stage_enum(s.stage);
            const GLuint stage = glCreateShader(type);
            const char* text = s.code.c_str();
            glShaderSource(stage, 1, &text, nullptr);
            glCompileShader(stage);
            glAttachShader(build.program, stage);
            build.stages.push_back({stage, type});
        }
        glLinkProgram(build.program);
        return build;
    }

    GLuint ShaderBuilder::complete(Build build, const std::string& key)
    {
        if (build.cached)
        {
            ++counts.loaded;
            return build.program;
        }
        GLint linked = 0;
        glGetProgramiv(build.program, GL_LINK_STATUS, &linked);
        std::string error;
        if (!linked)
        {
            for (const auto& [stage, type] : build.stages)
            {
                GLint ok = 0;
                glGetShaderiv(stage, GL_COMPILE_STATUS, &ok);
                if (ok)
                    continue;
                GLint len = 0;
                glGetShaderiv(stage, GL_INFO_LOG_LENGTH, &len);
                std::string log(size_t(std::max(len, 1)), '\0');
                glGetShaderInfoLog(stage, GLsizei(log.size()), nullptr, log.data());
                error = std::format("[shader] {} compile failed:\n{}\n", stage_name(type), log.c_str());
                break;
            }
            if (error.empty())
            {
                GLint len = 0;
                glGetProgramiv(build.program, GL_INFO_LOG_LENGTH, &len);
                std::string log(size_t(std::max(len, 1)), '\0');
                glGetProgramInfoLog(build.program, GLsizei(log.size()), nullptr, log.data());
                error = std::format("[shader] link failed:\n{}\n", log.c_str());
            }
        }
        for (const auto& [stage, type] : build.stages)
        {
            glDetachShader(build.program, stage);
            glDeleteShader(stage);
        }
        if (!linked)
        {
            glDeleteProgram(build.program);
            throw std::runtime_error(error);
        }
        ++counts.compiled;
        save(key, build.program);
        return build.program;
    }

    std::string ShaderBuilder::begin(const rhi::ShaderDesc& desc)
    {
        const Timer timer(counts.seconds);
        std::string key = key_of(desc);
        if (builds.empty())
            lastFinish = clock::now();
        if (!builds.contains(key))
            builds.emplace(key, start(desc, key));
        return key;
    }

    bool ShaderBuilder::ready(const std::string& key)
    {
        const auto it = builds.find(key);
        if (!parallel || it == builds.end() || it->second.cached)
            return true;
        GLint done = 0;
        glGetProgramiv(it->second.program, GL_COMPLETION_STATUS_KHR, &done);
        if (done)
            return true;
        if (clock::now() - lastFinish < patience)
            return false;
        if (patience != stalled_patience)
            LOG(Warn) << "[opengl] the driver stopped reporting finished programs, waiting for " << builds.size()
                      << " directly";
        patience = stalled_patience;
        return true;
    }

    GLuint ShaderBuilder::finish(const rhi::ShaderDesc& desc, bool& compute)
    {
        const Timer timer(counts.seconds);
        compute = std::any_of(desc.stages.begin(), desc.stages.end(),
                              [](const rhi::ShaderStageCode& s) { return s.stage == rhi::ShaderStage::Compute; });
        const std::string key = key_of(desc);
        auto begun = builds.extract(key);
        const GLuint program = complete(begun ? std::move(begun.mapped()) : start(desc, key), key);
        lastFinish = clock::now();
        return program;
    }
}
