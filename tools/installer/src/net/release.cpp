#include "net/release.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <charconv>

namespace net
{
    namespace
    {
#if defined(_WIN32)
        constexpr std::string_view platform_tag = "windows-x64";
#elif defined(__APPLE__) && defined(__aarch64__)
        constexpr std::string_view platform_tag = "macos-arm64";
#elif defined(__APPLE__)
        constexpr std::string_view platform_tag = "macos-x64";
#else
        constexpr std::string_view platform_tag = "linux-x64";
#endif

        std::string string_field(const nlohmann::json& j, const char* key)
        {
            const auto it = j.find(key);
            return (it != j.end() && it->is_string()) ? it->get<std::string>() : std::string();
        }

        std::array<int, 3> parse_version(std::string_view s)
        {
            std::array<int, 3> out{0, 0, 0};
            if (!s.empty() && (s.front() == 'v' || s.front() == 'V'))
                s.remove_prefix(1);

            for (int& part : out)
            {
                const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), part);
                if (ec != std::errc{})
                    break;
                s.remove_prefix(size_t(ptr - s.data()));
                if (s.empty() || s.front() != '.')
                    break;
                s.remove_prefix(1);
            }
            return out;
        }
    }

    std::string latest_release_url(std::string_view owner, std::string_view repo)
    {
        return "https://api.github.com/repos/" + std::string(owner) + "/" + std::string(repo) + "/releases/latest";
    }

    std::vector<std::string> github_headers()
    {
        return {"Accept: application/vnd.github+json", "X-GitHub-Api-Version: 2022-11-28"};
    }

    std::optional<ReleaseInfo> parse_release(const std::string& text)
    {
        const nlohmann::json root = nlohmann::json::parse(text, nullptr, false);
        if (root.is_discarded() || !root.is_object())
            return std::nullopt;

        ReleaseInfo release;
        release.tag = string_field(root, "tag_name");
        release.notes = string_field(root, "body");
        if (release.tag.empty())
            return std::nullopt;

        const auto assets = root.find("assets");
        if (assets != root.end() && assets->is_array())
            for (const auto& a : *assets)
            {
                ReleaseAsset asset;
                asset.name = string_field(a, "name");
                asset.url = string_field(a, "browser_download_url");
                if (const auto size = a.find("size"); size != a.end() && size->is_number_unsigned())
                    asset.size = size->get<std::uint64_t>();

                const std::string digest = string_field(a, "digest");
                if (digest.starts_with("sha256:"))
                    asset.sha256 = digest.substr(7);

                if (!asset.name.empty() && !asset.url.empty())
                    release.assets.push_back(std::move(asset));
            }

        return release;
    }

    const ReleaseAsset* find_platform_asset(const ReleaseInfo& release)
    {
        for (const auto& asset : release.assets)
            if (asset.name.find(platform_tag) != std::string::npos && asset.name.ends_with(".zip"))
                return &asset;
        return nullptr;
    }

    bool is_newer(std::string_view remoteTag, std::string_view localVersion)
    {
        return parse_version(remoteTag) > parse_version(localVersion);
    }
}
