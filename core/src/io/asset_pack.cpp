#include "io/asset_pack.hpp"

#include "io/filesystem.hpp"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace
{
    struct PackHeader
    {
        char magic[4];
        u32 version;
        u64 size;
        u64 sourceSize;
        u64 sourceModified;
        u64 schema;
        u32 count;
        u32 nameBytes;
    };

    struct PackEntry
    {
        u64 offset;
        u64 size;
        u32 name;
        u32 nameSize;
    };

    size_t align_up(size_t v, size_t a) { return (v + a - 1) / a * a; }

    PackHeader read_header(std::span<const byte> bytes)
    {
        PackHeader h{};
        if (!pack::is_pack(bytes))
            throw std::runtime_error("asset pack: bad header");
        std::memcpy(&h, bytes.data(), sizeof(h));
        return h;
    }
}

std::optional<pack::SourceStamp> pack::stamp_of(const std::string& path)
{
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec)
        return std::nullopt;
    const auto time = std::filesystem::last_write_time(path, ec);
    if (ec)
        return std::nullopt;
    return SourceStamp{u64(size), u64(time.time_since_epoch().count())};
}

bool pack::is_pack(std::span<const byte> bytes)
{
    PackHeader h{};
    if (bytes.size() < sizeof(h))
        return false;
    std::memcpy(&h, bytes.data(), sizeof(h));
    return std::memcmp(h.magic, "GPAK", 4) == 0 && h.version == pack_version && h.size == bytes.size();
}

pack::SourceStamp pack::read_stamp(std::span<const byte> bytes)
{
    const PackHeader h = read_header(bytes);
    return {h.sourceSize, h.sourceModified, h.schema};
}

std::vector<pack::Entry> pack::read_entries(std::span<const byte> bytes)
{
    const PackHeader h = read_header(bytes);
    const size_t table = sizeof(PackHeader), names = table + size_t(h.count) * sizeof(PackEntry);
    if (names + h.nameBytes > bytes.size())
        throw std::runtime_error("asset pack: bad entry table");

    std::vector<Entry> out;
    out.reserve(h.count);
    for (u32 i = 0; i < h.count; ++i)
    {
        PackEntry e;
        std::memcpy(&e, bytes.data() + table + size_t(i) * sizeof(e), sizeof(e));
        if (size_t(e.name) + e.nameSize > h.nameBytes || e.offset > bytes.size() || e.size > bytes.size() - e.offset)
            throw std::runtime_error("asset pack: bad entry");
        out.push_back({{reinterpret_cast<const char*>(bytes.data()) + names + e.name, e.nameSize},
                       bytes.subspan(size_t(e.offset), size_t(e.size))});
    }
    return out;
}

std::vector<byte> pack::build(const std::vector<Input>& entries, const SourceStamp& stamp)
{
    std::string names;
    std::vector<PackEntry> table;
    size_t nameBytes = 0;
    for (const Input& e : entries)
        nameBytes += e.name.size();
    size_t at = align_up(sizeof(PackHeader) + entries.size() * sizeof(PackEntry) + nameBytes, entry_alignment);
    for (const Input& e : entries)
    {
        table.push_back({at, e.data.size(), u32(names.size()), u32(e.name.size())});
        names += e.name;
        at = align_up(at + e.data.size(), entry_alignment);
    }

    std::vector<byte> out(at);
    const PackHeader h{{'G', 'P', 'A', 'K'}, pack_version, at, stamp.size, stamp.modified, stamp.schema,
                       u32(entries.size()), u32(names.size())};
    std::memcpy(out.data(), &h, sizeof(h));
    if (!table.empty())
        std::memcpy(out.data() + sizeof(h), table.data(), table.size() * sizeof(PackEntry));
    std::copy(names.begin(), names.end(), out.begin() + std::ptrdiff_t(sizeof(h) + table.size() * sizeof(PackEntry)));
    for (size_t i = 0; i < entries.size(); ++i)
        std::copy(entries[i].data.begin(), entries[i].data.end(), out.begin() + std::ptrdiff_t(table[i].offset));
    return out;
}

void pack::write_file(const std::string& path, std::span<const byte> bytes)
{
    const std::filesystem::path target(path);
    std::filesystem::create_directories(target.parent_path());
    std::filesystem::path temp = target;
    temp += "." + std::to_string(std::hash<std::thread::id>{}(std::this_thread::get_id())) + ".tmp";
    {
        std::ofstream file(temp, std::ios::binary | std::ios::trunc);
        file.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        file.close();
        if (!file)
        {
            std::error_code ec;
            std::filesystem::remove(temp, ec);
            throw std::runtime_error("couldn't write " + path);
        }
    }
    filesys::replace_file(temp, target);
}

bool pack::is_record(std::span<const byte> bytes)
{
    return bytes.size() >= sizeof(RecordHeader) && std::memcmp(bytes.data(), "GREC", 4) == 0;
}

std::span<const byte> pack::open_record(std::span<const byte> bytes, u32 layout)
{
    RecordHeader h;
    std::memcpy(&h, bytes.data(), sizeof(h));
    if (h.layout != layout || h.size != bytes.size() - sizeof(h))
        throw std::runtime_error("asset pack: record was written by a different version");
    return bytes.subspan(sizeof(h));
}
