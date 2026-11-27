#include "game/gpu_preference.hpp"

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>

int gpu_preference_level(std::string choice)
{
    std::transform(choice.begin(), choice.end(), choice.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    for (const char* high : {"dgpu", "nvidia", "amd", "discrete", "dedicated", "high", "high_performance"})
        if (choice == high)
            return 2;
    for (const char* low : {"igpu", "intel", "integrated", "low", "power_saving"})
        if (choice == low)
            return 1;
    return 0;
}

namespace
{

#ifdef _WIN32
    std::wstring with_preference(const std::wstring& current, int preference)
    {
        std::wstring out;
        size_t start = 0;
        while (start < current.size())
        {
            size_t end = current.find(L';', start);
            if (end == std::wstring::npos)
                end = current.size();
            const std::wstring item = current.substr(start, end - start);
            if (!item.empty() && item.rfind(L"GpuPreference=", 0) != 0)
                out += item + L";";
            start = end + 1;
        }
        if (preference != 0)
            out += L"GpuPreference=" + std::to_wstring(preference) + L";";
        return out;
    }
#endif
}

bool apply_gpu_preference(const std::string& choice)
{
#ifdef _WIN32
    if (std::getenv("SPLAT1_GPU_RELAUNCHED"))
        return false;

    wchar_t exe[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, exe, MAX_PATH) == 0)
        return false;

    HKEY key{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\DirectX\\UserGpuPreferences", 0, nullptr, 0,
                        KEY_QUERY_VALUE | KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return false;

    wchar_t stored[512]{};
    DWORD size = sizeof(stored) - sizeof(wchar_t);
    DWORD type = 0;
    const bool had =
        RegQueryValueExW(key, exe, nullptr, &type, reinterpret_cast<BYTE*>(stored), &size) == ERROR_SUCCESS &&
        type == REG_SZ;
    const std::wstring current = had ? std::wstring(stored) : std::wstring();
    const std::wstring wanted = with_preference(current, gpu_preference_level(choice));

    bool changed = false;
    if (wanted.empty())
    {
        if (had)
            changed = RegDeleteValueW(key, exe) == ERROR_SUCCESS;
    }
    else if (wanted != current)
        changed = RegSetValueExW(key, exe, 0, REG_SZ, reinterpret_cast<const BYTE*>(wanted.c_str()),
                                 DWORD((wanted.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    RegCloseKey(key);
    if (!changed)
        return false;

    SetEnvironmentVariableW(L"SPLAT1_GPU_RELAUNCHED", L"1");
    std::wstring commandLine = GetCommandLineW();
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(exe, commandLine.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
        return false;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
#else
    return false;
#endif
}
