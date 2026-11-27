#pragma once

#include <SDL.h>

#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <nfd.h>

namespace platform
{
    inline std::filesystem::path from_utf8(const char* s)
    {
        return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s)));
    }

    inline std::filesystem::path pref_path()
    {
        char* p = SDL_GetPrefPath("UntitledOutput", "GambitPC");
        if (!p)
            return std::filesystem::current_path();
        auto out = from_utf8(p);
        SDL_free(p);
        return out;
    }

    inline std::filesystem::path base_path()
    {
        char* p = SDL_GetBasePath();
        if (!p)
            return std::filesystem::current_path();
        auto out = from_utf8(p);
        SDL_free(p);
        return out;
    }

    inline std::optional<std::filesystem::path> env_path(const char* name)
    {
        const char* v = std::getenv(name);
        if (!v || !*v)
            return std::nullopt;
        return from_utf8(v);
    }

    inline std::optional<std::filesystem::path> cemu_config_dir()
    {
#if defined(_WIN32)
        if (auto appdata = env_path("APPDATA"))
            return *appdata / "Cemu";
#elif defined(__APPLE__)
        if (auto home = env_path("HOME"))
            return *home / "Library" / "Application Support" / "Cemu";
#else
        if (auto xdg = env_path("XDG_CONFIG_HOME"))
            return *xdg / "Cemu";
        if (auto home = env_path("HOME"))
            return *home / ".config" / "Cemu";
#endif
        return std::nullopt;
    }


    inline std::optional<std::filesystem::path> pick_folder(const std::filesystem::path& start = {})
    {
        const std::u8string startUtf8 = start.u8string();
        nfdu8char_t* out = nullptr;
        const nfdresult_t result = NFD_PickFolderU8(
            &out, startUtf8.empty() ? nullptr : reinterpret_cast<const nfdu8char_t*>(startUtf8.c_str()));

        if (result != NFD_OKAY)
            return std::nullopt;

        std::filesystem::path path(std::u8string(reinterpret_cast<const char8_t*>(out)));
        NFD_FreePathU8(out);
        return path;
    }

    inline std::optional<std::filesystem::path> pick_file(const nfdu8filteritem_t* filters, nfdfiltersize_t count,
                                                          const std::filesystem::path& start = {})
    {
        const std::u8string startUtf8 = start.u8string();
        nfdu8char_t* out = nullptr;
        const nfdresult_t result = NFD_OpenDialogU8(
            &out, filters, count, startUtf8.empty() ? nullptr : reinterpret_cast<const nfdu8char_t*>(startUtf8.c_str()));

        if (result != NFD_OKAY)
            return std::nullopt;

        std::filesystem::path path(std::u8string(reinterpret_cast<const char8_t*>(out)));
        NFD_FreePathU8(out);
        return path;
    }
}