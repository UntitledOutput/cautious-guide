#include "core/engine.hpp"
#include "game/game.hpp"
#include "game/gpu_preference.hpp"

#include <SDL.h>

#include <csignal>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

static std::string as_dir(std::string p)
{
    std::replace(p.begin(), p.end(), '\\', '/');
    if (!p.empty() && p.back() != '/')
        p += '/';
    return p;
}

static filesys::FilesystemConfiguration load_fs_config()
{
    filesys::FilesystemConfiguration fs;
    std::ifstream in("splat1.cfg");
    std::string line;
    while (std::getline(in, line))
    {
        const size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string key = line.substr(0, eq);
        const std::string value = as_dir(line.substr(eq + 1));
        if (key == "game_path")
            fs.localPath = value;
        else if (key == "update_path")
            fs.overlayPaths.push_back(value);
    }
    if (fs.localPath.empty())
        throw std::runtime_error("splat1.cfg needs game_path=<your Splatoon content folder>");
    if (!std::filesystem::exists(fs.localPath + "Pack/Player.pack"))
        throw std::runtime_error("game_path doesn't look like a Splatoon content folder: " + fs.localPath);
    return fs;
}

static std::string config_value(const std::string& wanted, const std::string& fallback)
{
    std::ifstream in("splat1.cfg");
    std::string line;
    while (std::getline(in, line))
    {
        const size_t eq = line.find('=');
        if (eq != std::string::npos && line.substr(0, eq) == wanted)
            return line.substr(eq + 1);
    }
    return fallback;
}

static void load_config(SplatGame& game)
{
    filesys::FilesystemConfiguration fs;
    std::ifstream in("splat1.cfg");
    std::string line;
    while (std::getline(in, line))
    {
        const size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string key = line.substr(0, eq);
        const std::string value = line.substr(eq + 1);

        game.config[key] = value;
    }
}

#if defined(_MSC_VER) && !defined(NDEBUG)
extern "C" __declspec(dllimport) int __stdcall IsDebuggerPresent();

static void break_on_abort(int)
{
    if (IsDebuggerPresent())
        __debugbreak();
}
#endif

int main(int argc, char* argv[])
{
#if defined(_MSC_VER) && !defined(NDEBUG)
    std::signal(SIGABRT, break_on_abort);
#endif

    if (apply_gpu_preference(config_value("gpu", "dgpu")))
        return 0;

    try
    {
        Engine engine({.window = {.title = "Splat1"}, .filesystem = load_fs_config()});
        SplatGame game;
        load_config(game);
        return engine.start(game);
    }
    catch (const std::exception& e)
    {
        std::fprintf(stderr, "Fatal error: %s\n", e.what());
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Fatal error", e.what(), nullptr);

        return 1;
    }
}
