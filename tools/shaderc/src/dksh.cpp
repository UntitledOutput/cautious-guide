#include "shaderc/dksh.hpp"

#include <atomic>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
#endif

namespace shaderc
{
    namespace
    {
        namespace fs = std::filesystem;

        // deletes the working folder on every way out
        struct TempFolder
        {
            fs::path path;

            TempFolder()
            {
                static std::atomic<unsigned> next{0};
#ifdef _WIN32
                const unsigned long process = GetCurrentProcessId();
#else
                const unsigned long process = static_cast<unsigned long>(getpid());
#endif
                path = fs::temp_directory_path() / ("uam_" + std::to_string(process) + "_" + std::to_string(next++));
                fs::create_directories(path);
            }

            ~TempFolder()
            {
                std::error_code ec;
                fs::remove_all(path, ec);
            }
        };

        std::string read_file(const fs::path& path)
        {
            std::ifstream in(path, std::ios::binary);
            return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        }

#ifdef _WIN32
        bool run(const std::string& program, const std::vector<std::string>& args, const fs::path& output)
        {
            std::wstring line = L"\"" + fs::path(program).wstring() + L"\"";
            for (const std::string& a : args)
                line += L" \"" + fs::path(a).wstring() + L"\"";

            SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
            HANDLE file = CreateFileW(output.wstring().c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);

            STARTUPINFOW startup{};
            startup.cb = sizeof(startup);
            startup.dwFlags = STARTF_USESTDHANDLES;
            startup.hStdOutput = file;
            startup.hStdError = file;
            PROCESS_INFORMATION process{};
            const BOOL started = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                                                nullptr, &startup, &process);
            DWORD code = 1;
            if (started)
            {
                WaitForSingleObject(process.hProcess, INFINITE);
                GetExitCodeProcess(process.hProcess, &code);
                CloseHandle(process.hThread);
                CloseHandle(process.hProcess);
            }

            if (file != INVALID_HANDLE_VALUE)
                CloseHandle(file);
            return started && code == 0;
        }
#else
        bool run(const std::string& program, const std::vector<std::string>& args, const fs::path& output)
        {
            std::vector<char*> argv;
            argv.push_back(const_cast<char*>(program.c_str()));
            for (const std::string& a : args)
                argv.push_back(const_cast<char*>(a.c_str()));
            argv.push_back(nullptr);

            posix_spawn_file_actions_t actions;
            posix_spawn_file_actions_init(&actions);
            posix_spawn_file_actions_addopen(&actions, 1, output.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
            posix_spawn_file_actions_adddup2(&actions, 1, 2);
            pid_t child = 0;
            const bool started = posix_spawnp(&child, program.c_str(), &actions, nullptr, argv.data(), environ) == 0;
            posix_spawn_file_actions_destroy(&actions);
            if (!started)
                return false;

            int status = 0;
            while (waitpid(child, &status, 0) < 0)
                if (errno != EINTR)
                    return false;
            return WIFEXITED(status) && WEXITSTATUS(status) == 0;
        }
#endif

        // uam stops at GLSL 4.30 and the shaders use nothing newer
        std::string lower_version(const std::string& glsl)
        {
            const std::size_t at = glsl.find("#version");
            if (at == std::string::npos)
                return "#version 430\n" + glsl;

            const std::size_t end = glsl.find('\n', at);
            return glsl.substr(0, at) + "#version 430" + (end == std::string::npos ? "\n" : glsl.substr(end));
        }

        // returning early from main becomes an instruction that emulators ignore
        // uam turns it into plain branches in any other function
        std::string wrap_main(std::string glsl)
        {
            const std::string entry = "void main()";
            const std::size_t at = glsl.find(entry);
            if (at == std::string::npos || glsl.find("return;", at) == std::string::npos)
                return glsl;

            glsl.replace(at, entry.size(), "void main_steps()");
            return glsl + "\nvoid main()\n{\n    main_steps();\n}\n";
        }
    }

    std::string find_uam()
    {
#ifdef _WIN32
        const std::string name = "uam.exe";
#else
        const std::string name = "uam";
#endif
        if (const char* path = std::getenv("ENGINE_UAM"); path && *path)
            return path;

        if (const char* root = std::getenv("DEVKITPRO"); root && *root)
        {
            const fs::path path = fs::path(root) / "tools" / "bin" / name;
            std::error_code ec;
            if (fs::exists(path, ec))
                return path.string();
        }
        return name;
    }

    bool compile_dksh(Program& program, const std::string& uam, std::string& log)
    {
        try
        {
            const TempFolder temp;
            for (StageOutput& stage : program.stages)
            {
                const std::string name = stage_name(stage.stage);
                const fs::path source = temp.path / (name + ".glsl");
                const fs::path binary = temp.path / (name + ".dksh");
                const fs::path messages = temp.path / (name + ".txt");
                if (stage.glsl.empty())
                {
                    log = program.name + "." + name + " has no GLSL to compile";
                    return false;
                }

                {
                    std::ofstream out(source, std::ios::binary);
                    out << wrap_main(lower_version(stage.glsl));
                }

                const bool ok = run(uam, {"-s", name, "-o", binary.string(), source.string()}, messages);
                stage.dksh = ok ? read_file(binary) : std::string();
                if (stage.dksh.empty())
                {
                    log = program.name + "." + name + ": " + read_file(messages);
                    return false;
                }
            }
        }
        catch (const std::exception& e)
        {
            log = e.what();
            return false;
        }
        return true;
    }
}
