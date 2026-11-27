#include <charconv>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "util.hpp"

namespace fs = std::filesystem;

struct CemuInstall
{
    fs::path configDir;
    fs::path mlc;
    std::vector<fs::path> gamePaths;
};

static std::string read_text(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

static std::string xml_unescape(std::string s)
{
    const std::pair<const char*, const char*> table[] = {{"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}};
    for (const auto& [from, to] : table)
        for (size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + 1))
            s.replace(at, std::strlen(from), to);
    return s;
}

static std::string_view trim(std::string_view s)
{
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n'))
        s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n'))
        s.remove_suffix(1);
    return s;
}

static std::string xml_unescape(std::string_view in)
{
    std::string s(in);
    const std::pair<const char*, const char*> table[] = {{"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}, {"&amp;", "&"}};
    for (const auto& [from, to] : table)
        for (size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + std::strlen(to)))
            s.replace(at, std::strlen(from), to);
    return s;
}

static std::vector<std::string> xml_values(std::string_view xml, std::string_view tag)
{
    std::vector<std::string> out;
    const std::string open = "<" + std::string(tag);
    const std::string close = "</" + std::string(tag) + ">";

    size_t at = 0;
    while ((at = xml.find(open, at)) != std::string_view::npos)
    {
        const size_t after = at + open.size();
        if (after >= xml.size())
            break;

        const char next = xml[after];
        if (next != '>' && next != ' ' && next != '\t' && next != '\r' && next != '\n' && next != '/')
        {
            at = after;
            continue;
        }

        const size_t tagEnd = xml.find('>', after);
        if (tagEnd == std::string_view::npos)
            break;

        if (xml[tagEnd - 1] == '/')
        {
            out.emplace_back();
            at = tagEnd + 1;
            continue;
        }

        const size_t valueStart = tagEnd + 1;
        const size_t valueEnd = xml.find(close, valueStart);
        if (valueEnd == std::string_view::npos)
            break;

        out.push_back(xml_unescape(trim(xml.substr(valueStart, valueEnd - valueStart))));
        at = valueEnd + close.size();
    }
    return out;
}

static std::optional<std::string> xml_value(std::string_view xml, std::string_view tag)
{
    auto values = xml_values(xml, tag);
    if (values.empty())
        return std::nullopt;
    return std::move(values.front());
}

static fs::path utf8_path(const std::string& s)
{
    return fs::path(std::u8string(s.begin(), s.end()));
}

static fs::path resolve(const fs::path& base, const fs::path& p)
{
    return p.is_absolute() ? p : (base / p).lexically_normal();
}

inline std::optional<CemuInstall> read_cemu_config(const fs::path& configDir, const fs::path& cemuDir)
{
    const fs::path settings = configDir / "settings.xml";
    if (!fs::exists(settings))
        return std::nullopt;

    const std::string xml = read_text(settings);
    CemuInstall install{configDir, configDir / "mlc01", {}};

    const auto mlc = xml_values(xml, "mlc_path");
    if (!mlc.empty() && !mlc[0].empty())
        install.mlc = resolve(cemuDir, utf8_path(mlc[0]));

    const size_t gp = xml.find("<GamePaths>");
    const size_t gpEnd = xml.find("</GamePaths>");
    if (gp != std::string::npos && gpEnd != std::string::npos)
        for (const auto& entry : xml_values(xml.substr(gp, gpEnd - gp), "Entry"))
            install.gamePaths.push_back(resolve(cemuDir, utf8_path(entry)));

    if (!fs::exists(install.mlc / "usr" / "title"))
        return std::nullopt;
    return install;
}

inline std::vector<CemuInstall> find_cemu_installs(const std::vector<fs::path>& userCemuDirs)
{
    std::vector<std::pair<fs::path, fs::path>> candidates;

    for (const auto& dir : userCemuDirs)
    {
        candidates.push_back({dir / "portable", dir});
        candidates.push_back({dir, dir});
    }
    if (auto dir = platform::cemu_config_dir())
        candidates.push_back({*dir, *dir});
#if !defined(_WIN32) && !defined(__APPLE__)
    if (auto home = platform::env_path("HOME"))
        candidates.push_back({*home / ".local" / "share" / "Cemu", *home / ".local" / "share" / "Cemu"});
#endif

    std::vector<CemuInstall> found;
    for (const auto& [config, cemu] : candidates)
        if (auto install = read_cemu_config(config, cemu))
            found.push_back(*install);
    return found;
}

struct TitleEntry
{
    fs::path path;
    std::string productCode;
    std::uint64_t titleId = 0;
    std::uint32_t version = 0;
    bool isUpdate = false;
};

struct SplatoonTitles
{
    std::optional<TitleEntry> game;
    std::optional<TitleEntry> update;
};

inline std::optional<TitleEntry> read_title_entry(const fs::path& dir)
{
    std::error_code ec;
    const fs::path meta = dir / "meta" / "meta.xml";
    if (!fs::is_regular_file(meta, ec))
        return std::nullopt;

    const std::string xml = read_text(meta);
    const auto product = xml_value(xml, "product_code");
    const auto titleId = xml_value(xml, "title_id");
    if (!product || !titleId)
        return std::nullopt;

    TitleEntry entry{dir, *product};
    if (std::from_chars(titleId->data(), titleId->data() + titleId->size(), entry.titleId, 16).ec != std::errc{})
        return std::nullopt;
    if (const auto version = xml_value(xml, "title_version"))
        std::from_chars(version->data(), version->data() + version->size(), entry.version);
    return entry;
}

inline void collect_titles(const fs::path& root, bool isUpdate, std::vector<TitleEntry>& out)
{
    std::error_code ec;
    for (const auto& child : fs::directory_iterator(root, fs::directory_options::skip_permission_denied, ec))
        if (child.is_directory(ec))
            if (auto entry = read_title_entry(child.path()))
            {
                entry->isUpdate = isUpdate;
                out.push_back(std::move(*entry));
            }
}

inline bool is_update_group(const fs::path& group)
{
    std::string name = group.filename().string();
    for (char& c : name)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    return name == "0005000e";
}

inline SplatoonTitles find_splatoon(const std::vector<CemuInstall>& installs)
{
    std::vector<TitleEntry> titles;
    for (const auto& install : installs)
    {
        std::error_code ec;
        for (const auto& group : fs::directory_iterator(install.mlc / "usr" / "title", ec))
            if (group.is_directory(ec))
                collect_titles(group.path(), is_update_group(group.path()), titles);
        for (const auto& gamePath : install.gamePaths)
            collect_titles(gamePath, false, titles);
    }

    SplatoonTitles found;
    for (const auto& t : titles)
        if (!t.isUpdate && t.productCode.starts_with("WUP-P-AGM"))
            if (!found.game || t.version < found.game->version)
                found.game = t;

    if (found.game)
        for (const auto& t : titles)
            if (t.isUpdate && (t.titleId & 0xFFFFFFFFull) == (found.game->titleId & 0xFFFFFFFFull))
                if (!found.update || t.version > found.update->version)
                    found.update = t;

    return found;
}