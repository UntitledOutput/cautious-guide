#pragma once
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>

#include "net/download.hpp"
#include "ui/ui.hpp"

struct GameManifest {
    std::string id;
    std::string name;
    std::string version;
    std::string buildId;
    std::uint64_t buildNumber = 0;
    std::string commit;
    std::string channel;
    std::string platform;
    std::string built;
    std::string executable;
};

class Application {

public:
    static Application* instance;
    Application();

    int run();

    std::filesystem::path prefDirectory() {return prefDir;}
    std::filesystem::path baseDirectory() {return baseDir;}

    bool isValueInConfig(std::string_view name, std::string* value = nullptr) {
        if (infoCfg.contains(name.data())) {
            if (value)
                *value = infoCfg[name.data()];
            return true;
        }
        return false;
    }

    std::string getValueInConfig(std::string_view name) {
        std::string v;
        if (isValueInConfig(name, &v)) {
            return v;
        }
        return "";
    }

    void setValueInConfig(std::string_view name, std::string value);

    const std::optional<GameManifest>& installedManifest() const { return manifest; }
    bool reloadManifest();
    bool playGame(std::string& error);

    std::unique_ptr<net::Downloader> downloader;

private:
    bool running = true;

    UIWindow* mainWindow;

    UIWindowFactory windowFactory;
    std::unique_ptr<input::Input> input;

    std::filesystem::path prefDir;
    std::filesystem::path baseDir;

    std::map<std::string, std::string> infoCfg;
    std::optional<GameManifest> manifest;

    bool writeGameConfig(const std::filesystem::path& installDir, std::string& error);

};
