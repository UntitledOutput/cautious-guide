#pragma once

#include "graphics/render.hpp"

#include <filesystem>
#include <shaderc/shader_program.hpp>
#include <string>
#include <utility>
#include <vector>

class graphics::RenderMgr::ShaderWatcher
{
public:
    struct Entry
    {
        u32 handle = 0;
        bool compute = false;
        shaderc::Program program;
        std::vector<std::pair<std::string, std::filesystem::file_time_type>> files;
    };

    void watch(u32 handle, bool compute, const shaderc::Program& program)
    {
        for (Entry& e : entries)
            if (e.handle == handle && e.compute == compute)
            {
                e.program = program;
                e.files = stamps(program);
                return;
            }
        entries.push_back({handle, compute, program, stamps(program)});
    }

    template <class F>
    void poll(float dt, F&& changed)
    {
        timer += dt;
        if (timer < 0.5f)
            return;
        timer = 0.0f;
        for (Entry& e : entries)
        {
            bool dirty = false;
            for (auto& [path, time] : e.files)
            {
                std::error_code ec;
                const auto now = std::filesystem::last_write_time(path, ec);
                if (!ec && now != time)
                {
                    time = now;
                    dirty = true;
                }
            }
            if (dirty)
                changed(e);
        }
    }

    static std::vector<std::pair<std::string, std::filesystem::file_time_type>> stamps(const shaderc::Program& p)
    {
        std::vector<std::pair<std::string, std::filesystem::file_time_type>> out;
        for (const std::string& s : p.sources)
        {
            std::error_code ec;
            out.emplace_back(s, std::filesystem::last_write_time(s, ec));
        }
        return out;
    }

private:
    std::vector<Entry> entries;
    float timer = 0.0f;
};
