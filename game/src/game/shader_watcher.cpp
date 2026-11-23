#include "game/shader_watcher.hpp"

#include "core/engine.hpp"

#include <cstdio>
#include <exception>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace
{
    std::filesystem::file_time_type newest_write(Engine& engine, const std::vector<std::string>& paths)
    {
        std::filesystem::file_time_type t{};
        for (const auto& p : paths)
        {
            std::error_code ec;
            const auto w = std::filesystem::last_write_time(engine.filesystem().resolve_path(p), ec);
            if (!ec && w > t)
                t = w;
        }
        return t;
    }
}

void ShaderWatcher::watch(Engine& engine, graphics::ShaderHandle shader, std::string vert, std::string frag)
{
    Entry e;
    e.paths = {vert, frag};
    e.reload = [&engine, shader, vert, frag](std::string* err)
    {
        auto& fs = engine.filesystem();
        return engine.renderer().reload_shader(shader, {fs.read_file_str(vert), fs.read_file_str(frag)}, err);
    };
    e.stamp = newest_write(engine, e.paths);
    entries.push_back(std::move(e));
}

void ShaderWatcher::watch_compute(Engine& engine, graphics::ComputeShaderHandle shader, std::string path)
{
    Entry e;
    e.paths = {path};
    e.reload = [&engine, shader, path](std::string* err)
    { return engine.renderer().reload_compute_shader(shader, {engine.filesystem().read_file_str(path)}, err); };
    e.stamp = newest_write(engine, e.paths);
    entries.push_back(std::move(e));
}

void ShaderWatcher::poll(Engine& engine, double dt)
{
    timer += dt;
    if (timer < 0.5)
        return;
    timer = 0.0;

    for (auto& e : entries)
    {
        const auto t = newest_write(engine, e.paths);
        if (t == e.stamp)
            continue;
        e.stamp = t;

        std::string err;
        bool ok = false;
        try
        {
            ok = e.reload(&err);
        }
        catch (const std::exception& ex)
        {
            err = ex.what();
        }

        if (ok)
            std::printf("[shader] reloaded %s\n", e.paths.back().c_str());
        else
            std::printf("[shader] reload failed, keeping the old one:\n%s\n", err.c_str());
    }
}
