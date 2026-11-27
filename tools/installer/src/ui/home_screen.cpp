#include "ui/home/home_screen.hpp"

#include <imgui.h>

#include <string>

#include "application.hpp"
#include "fs/cemu.hpp"
#include "net/release.hpp"
#include "ui/imgui_style.hpp"

static void copy_path(char* buf, size_t len, const fs::path& p)
{
    const std::u8string s = p.u8string();
    std::snprintf(buf, len, "%s", reinterpret_cast<const char*>(s.c_str()));
}

static std::shared_ptr<net::DownloadJob> fetch_latest_release()
{
    return Application::instance->downloader->enqueue_text(net::latest_release_url("UntitledOutput", "gambit-releases"),
                                                           net::github_headers());
}

HomeScreen::HomeScreen() {
    if (!Application::instance->isValueInConfig("install_dir",nullptr)) {
        curState = 0;
    } else {

        copy_path(installationBuf, sizeof(installationBuf), Application::instance->getValueInConfig("install_dir"));
        copy_path(gameBuf, sizeof(gameBuf), Application::instance->getValueInConfig("game_dir"));
        copy_path(updBuf, sizeof(updBuf), Application::instance->getValueInConfig("upd_dir"));

        curState = Application::instance->installedManifest() ? 3 : 1;
    }
}

void HomeScreen::draw() {
    ImGui::BeginChild("##sidebar", ImVec2(220.0f, 0), ImGuiChildFlags_Borders);
    ImguiExt::BeginCentered("sidebar_title", true, true);
    ImguiExt::Display("GambitPC");
    ImguiExt::Caption("Splatoon PC launcher");
    ImguiExt::EndCentered();
    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::BeginChild("##content", ImVec2(0, 0));
    ImguiExt::BeginCentered("content_main", true, true);


    if (curState == 0) {
        ImguiExt::Header("No game installation found", true);
        ImguiExt::Body("Let's get started!", true);
        ImGui::Spacing();
        if (ImguiExt::CenterButton("Start installation")) {

            curState = 1;
        }
    } else if (curState == 1) {
        ImguiExt::Header("Installation directory", true);
        ImguiExt::FilePrompt("##install_dir",installationBuf,sizeof(installationBuf));
        ImGui::Spacing();

        ImGui::Dummy(ImVec2(0,50));

        ImguiExt::Header("Game directory", true);
        ImguiExt::FilePrompt("##game_dir",gameBuf,sizeof(gameBuf));
        ImGui::Spacing();

        ImguiExt::Header("Update (v288) directory", true);
        ImguiExt::FilePrompt("##v288_dir",updBuf,sizeof(updBuf));
        ImGui::Spacing();

        if (ImguiExt::CenterButton("Auto-find w/ Cemu")) {
            const auto found = find_splatoon(find_cemu_installs({}));
            if (found.game)
                copy_path(gameBuf, sizeof(gameBuf), found.game->path);
            if (found.update)
                copy_path(updBuf, sizeof(updBuf), found.update->path);
        }

        if (ImguiExt::CenterButton("Continue")) {
            curState = 2;

            Application::instance->setValueInConfig("install_dir", installationBuf);
            Application::instance->setValueInConfig("game_dir", gameBuf);
            Application::instance->setValueInConfig("upd_dir", updBuf);


            releaseJob = fetch_latest_release();
        }
    } else if (curState == 2) {
        if (installJob || releaseJob)
            ImGui::ProgressBar(releaseJob ? releaseJob->progress() : installJob->progress());
        else
            ImGui::ProgressBar(0);

        if (installJob) {
            if (installJob->state.load() == net::JobState::Failed)
                ImguiExt::Body(installJob->error_message().c_str(), true);
            if (ImguiExt::CenterButton("Cancel") && installJob->state.load() == net::JobState::Running)
                installJob->cancel.store(true);

            if (installJob->finished() && installJob->state.load() == net::JobState::Done) {
                if (ImguiExt::CenterButton("Continue")) {
                    Application::instance->reloadManifest();
                    curState = 3;
                    installJob.reset();
                    updateJob.reset();
                    updateChecked = false;
                    latestTag.clear();
                }
            }
        } else if (releaseJob) {
            if (releaseJob->state.load() == net::JobState::Failed)
                ImguiExt::Body(releaseJob->error_message().c_str(), true);
            if (ImguiExt::CenterButton("Cancel") && releaseJob->state.load() == net::JobState::Running)
                releaseJob->cancel.store(true);

            if (releaseJob && releaseJob->finished())
            {
                if (releaseJob->state.load() == net::JobState::Done)
                    if (auto release = net::parse_release(releaseJob->text()))
                            if (const auto* asset = net::find_platform_asset(*release)) {
                                installJob = Application::instance->downloader->enqueue(asset->url, std::filesystem::path(installationBuf) / asset->name, asset->sha256);
                                releaseJob.reset();
                            }
            }
        }
    } else if (curState == 3) {
        const auto& manifest = Application::instance->installedManifest();

        ImguiExt::Header("Game loaded!", true);
        if (manifest) {
            const std::string version = "Version " + manifest->version;
            const std::string build = "Build " + manifest->buildId;
            ImguiExt::Subheader(version.c_str(), true);
            ImguiExt::Caption(build.c_str(), true);
        } else {
            ImguiExt::Subheader("Unknown version", true);
        }

        if (!updateChecked) {
            updateChecked = true;
            updateJob = fetch_latest_release();
        }

        if (updateJob && updateJob->finished()) {
            if (updateJob->state.load() == net::JobState::Done)
                if (auto release = net::parse_release(updateJob->text()))
                    if (net::find_platform_asset(*release) && (!manifest || net::is_newer(release->tag, manifest->version)))
                        latestTag = release->tag;
            updateJob.reset();
        }

        ImGui::Dummy(ImVec2(0,25));

        if (!latestTag.empty()) {
            const std::string available = "Update available: " + latestTag;
            ImguiExt::Body(available.c_str(), true);
            if (ImguiExt::CenterButton("Update")) {
                latestTag.clear();
                releaseJob = fetch_latest_release();
                curState = 2;
            }
        }

        if (ImguiExt::CenterButton("Play")) {
            playError.clear();
            if (!Application::instance->playGame(playError) && playError.empty())
                playError = "Could not start the game";
        }

        if (!playError.empty())
            ImguiExt::Body(playError.c_str(), true);
    }

    ImguiExt::EndCentered();
    ImGui::EndChild();
}

WindowDescription HomeScreen::window_desc() {
    return {
        .title = "Home",
        640,
        360
    };
}
