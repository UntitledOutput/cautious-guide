#pragma once
#include <memory>
#include <string>

#include "../ui.hpp"
#include "net/download.hpp"

class HomeScreen : public UIScreen {
public:
    HomeScreen();

    void draw() override;

    WindowDescription window_desc() override;

private:

    // 0 - no install, pure home
        // 1 - no install, asking for dirs
        // 2 - no install, installing
    // 3 - install

    int curState = 0;
    char installationBuf[1024] = {};
    char gameBuf[1024] = {};
    char updBuf[1024] = {};
    std::shared_ptr<net::DownloadJob> installJob;
    std::shared_ptr<net::DownloadJob> releaseJob;
    std::shared_ptr<net::DownloadJob> updateJob;
    bool updateChecked = false;
    std::string latestTag;
    std::string playError;
};
