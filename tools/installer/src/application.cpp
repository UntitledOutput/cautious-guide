#include "application.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <map>
#include <string>
#include <system_error>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "fs/util.hpp"
#include "input/input.hpp"
#include "ui/imgui_style.hpp"
#include "ui/home/home_screen.hpp"

Application* Application::instance = nullptr;

static std::string manifest_string(const nlohmann::json& j, const char* key) {
    const auto it = j.find(key);
    return (it != j.end() && it->is_string()) ? it->get<std::string>() : std::string();
}

static std::string config_path_value(const std::string& path) {
    std::string out = path;
    std::replace(out.begin(), out.end(), '\\', '/');
    while (out.size() > 1 && out.back() == '/')
        out.pop_back();
    return out;
}

static bool launch_process(const std::filesystem::path& exe, const std::filesystem::path& workingDir, std::string& error) {
#if defined(_WIN32)
    std::wstring commandLine = L"\"" + exe.wstring() + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), commandLine.data(), nullptr, nullptr, FALSE, 0, nullptr, workingDir.c_str(), &si, &pi)) {
        error = "Could not start the game (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
#else
    if (access(exe.c_str(), X_OK) != 0) {
        error = "The game isn't executable: " + exe.string();
        return false;
    }

    const pid_t child = fork();
    if (child < 0) {
        error = "Could not start the game (fork failed)";
        return false;
    }

    if (child == 0) {
        setsid();
        if (fork() != 0)
            _exit(0);
        if (chdir(workingDir.c_str()) != 0)
            _exit(127);
        execl(exe.c_str(), exe.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }

    int status = 0;
    waitpid(child, &status, 0);
    return true;
#endif
}

static std::optional<GameManifest> read_game_manifest(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return std::nullopt;

    const nlohmann::json root = nlohmann::json::parse(in, nullptr, false);
    if (root.is_discarded() || !root.is_object())
        return std::nullopt;

    GameManifest m;
    m.id = manifest_string(root, "id");
    m.name = manifest_string(root, "name");
    m.version = manifest_string(root, "version");
    m.buildId = manifest_string(root, "build_id");
    m.commit = manifest_string(root, "commit");
    m.channel = manifest_string(root, "channel");
    m.platform = manifest_string(root, "platform");
    m.built = manifest_string(root, "built");
    m.executable = manifest_string(root, "executable");
    if (const auto it = root.find("build_number"); it != root.end() && it->is_number_unsigned())
        m.buildNumber = it->get<std::uint64_t>();

    if (m.version.empty())
        return std::nullopt;
    return m;
}


Application::Application() {

    prefDir = platform::pref_path();
    baseDir = platform::base_path();

    // check for install
    if (std::filesystem::exists(prefDir / "info.cfg")) {
        // we have some semblance of an install
        std::ifstream in(prefDir / "info.cfg");
        std::string line;
        while (std::getline(in, line))
        {
            const size_t eq = line.find('=');
            if (eq == std::string::npos)
                continue;
            const std::string key = line.substr(0, eq);
            const std::string value = line.substr(eq + 1);

            infoCfg[key] = value;
        }
    }

    reloadManifest();

    downloader = std::make_unique<net::Downloader>();

    instance = this;
    windowFactory = UIWindowFactory();

    input = std::make_unique<input::Input>();

    mainWindow = windowFactory.createUIWindow<HomeScreen>();

    NFD_Init();

}

int Application::run() {
    while (running) {
        input->begin_frame();

        running = windowFactory.update(*input);
    }

    NFD_Quit();

    windowFactory.destroy();

    return 0;
}

void Application::setValueInConfig(std::string_view name, std::string value) {
    // save to config
    infoCfg[name.data()] = std::move(value);

    // save info cfg
    auto path = prefDir / "info.cfg";

    std::ofstream out(path);
    out.clear();
    for (auto& info_cfg : infoCfg) {

        std::string key = info_cfg.first;
        std::string _value = info_cfg.second;

        auto data = (key + "="+_value)+"\n";

        out.write(data.c_str(), data.size());
    }
}

bool Application::reloadManifest() {
    manifest.reset();

    const std::string installDir = getValueInConfig("install_dir");
    if (installDir.empty())
        return false;

    manifest = read_game_manifest(platform::from_utf8(installDir.c_str()) / "manifest.json");
    return manifest.has_value();
}

bool Application::writeGameConfig(const std::filesystem::path& installDir, std::string& error) {
    const std::filesystem::path path = installDir / "splat1.cfg";

    std::map<std::string, std::string> values;
    {
        std::ifstream in(path);
        std::string line;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            const size_t eq = line.find('=');
            if (eq != std::string::npos)
                values[line.substr(0, eq)] = line.substr(eq + 1);
        }
    }

    std::string gameDir = getValueInConfig("game_dir");
    std::string updDir = getValueInConfig("upd_dir");
    if (gameDir.empty()) {
        error = "No game directory is set";
        return false;
    }

    gameDir = (std::filesystem::path(gameDir) / "content").string();
    updDir = (std::filesystem::path(updDir) / "content").string();

    std::error_code ec;
    if (!std::filesystem::exists(platform::from_utf8(gameDir.c_str()) / "Pack" / "Player.pack", ec)) {
        error = "The game directory doesn't look like Splatoon's content folder";
        return false;
    }

    values["game_path"] = config_path_value(gameDir);
    if (updDir.empty())
        values.erase("update_path");
    else
        values["update_path"] = config_path_value(updDir);

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        error = "Could not write " + path.string();
        return false;
    }
    for (const auto& [key, value] : values)
        out << key << '=' << value << '\n';
    return true;
}

bool Application::playGame(std::string& error) {
    if (!manifest || manifest->executable.empty()) {
        error = "The installed game has no manifest";
        return false;
    }

    const std::filesystem::path installDir = platform::from_utf8(getValueInConfig("install_dir").c_str());
    if (!writeGameConfig(installDir, error))
        return false;

    return launch_process(installDir / platform::from_utf8(manifest->executable.c_str()), installDir, error);
}
