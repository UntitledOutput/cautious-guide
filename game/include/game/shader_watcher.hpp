#pragma once

#include "graphics/render_types.hpp"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

class Engine;

class ShaderWatcher
{
public:
    void watch(Engine& engine, graphics::ShaderHandle shader, std::string vert, std::string frag);
    void watch_compute(Engine& engine, graphics::ComputeShaderHandle shader, std::string path);
    void poll(Engine& engine, double dt);

private:
    struct Entry
    {
        std::vector<std::string> paths;
        std::function<bool(std::string*)> reload;
        std::filesystem::file_time_type stamp{};
    };

    std::vector<Entry> entries;
    double timer = 0.0;
};
