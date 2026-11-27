#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace net
{
    struct ReleaseAsset
    {
        std::string name;
        std::string url;
        std::uint64_t size = 0;
        std::string sha256;
    };

    struct ReleaseInfo
    {
        std::string tag;
        std::string notes;
        std::vector<ReleaseAsset> assets;
    };

    std::string latest_release_url(std::string_view owner, std::string_view repo);
    std::vector<std::string> github_headers();

    std::optional<ReleaseInfo> parse_release(const std::string& json);
    const ReleaseAsset* find_platform_asset(const ReleaseInfo& release);

    bool is_newer(std::string_view remoteTag, std::string_view localVersion);
}
