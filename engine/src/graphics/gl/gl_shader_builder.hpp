#pragma once

#include "core/types.hpp"
#include "graphics/rhi/rhi_device.hpp"

#include <glad/glad.h>

#include <chrono>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace graphics::gl
{
    class ShaderBuilder
    {
    public:
        using MaxThreadsProc = void(APIENTRYP)(GLuint count);

        ShaderBuilder(std::filesystem::path folder, bool parallel, MaxThreadsProc maxThreads);
        ~ShaderBuilder();
        ShaderBuilder(const ShaderBuilder&) = delete;
        ShaderBuilder& operator=(const ShaderBuilder&) = delete;

        u32 slots() const { return parallel ? parallelSlots : 1; }

        const rhi::ShaderBuildStats& stats() const { return counts; }

        std::string begin(const rhi::ShaderDesc& desc);
        bool ready(const std::string& key);
        GLuint finish(const rhi::ShaderDesc& desc, bool& compute);

    private:
        using clock = std::chrono::steady_clock;

        struct Build
        {
            GLuint program = 0;
            std::vector<std::pair<GLuint, GLenum>> stages;
            bool cached = false;
        };

        std::string key_of(const rhi::ShaderDesc& desc) const;
        Build start(const rhi::ShaderDesc& desc, const std::string& key);
        GLuint complete(Build build, const std::string& key);
        GLuint load(const std::string& key);
        void save(const std::string& key, GLuint program) const;
        std::filesystem::path file_of(const std::string& key) const;

        std::filesystem::path folder;
        std::string driver;
        bool parallel = false;
        u32 parallelSlots = 1;
        std::unordered_map<std::string, Build> builds;
        rhi::ShaderBuildStats counts;
        clock::time_point lastFinish{};
        std::chrono::milliseconds patience{5000};
    };
}
