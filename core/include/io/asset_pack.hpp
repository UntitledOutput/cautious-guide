#pragma once

#include "core/types.hpp"
#include "io/serial.hpp"

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace pack
{
    constexpr u32 pack_version = 1;
    constexpr size_t entry_alignment = 64;

    struct SourceStamp
    {
        u64 size = 0;
        u64 modified = 0;
        u64 schema = 0;

        bool operator==(const SourceStamp&) const = default;
    };

    std::optional<SourceStamp> stamp_of(const std::string& path);

    struct Entry
    {
        std::string_view name;
        std::span<const byte> data;
    };

    struct Input
    {
        std::string name;
        std::vector<byte> data;
    };

    bool is_pack(std::span<const byte> bytes);
    std::vector<Entry> read_entries(std::span<const byte> bytes);
    SourceStamp read_stamp(std::span<const byte> bytes);
    std::vector<byte> build(const std::vector<Input>& entries, const SourceStamp& stamp = {});
    void write_file(const std::string& path, std::span<const byte> bytes);

    struct RecordHeader
    {
        char magic[4];
        u32 layout;
        u64 size;
    };

    std::span<const byte> open_record(std::span<const byte> bytes, u32 layout);
    bool is_record(std::span<const byte> bytes);

    template <class T>
    std::vector<byte> make_record(const T& value)
    {
        serial::Writer w;
        w.out.resize(sizeof(RecordHeader));
        w.write(value);
        const RecordHeader header{{'G', 'R', 'E', 'C'}, serial::layout_hash<T>(), w.out.size() - sizeof(RecordHeader)};
        std::memcpy(w.out.data(), &header, sizeof(header));
        return std::move(w.out);
    }

    template <class T>
    bool read_record(std::span<const byte> bytes, T& out, std::shared_ptr<const void> owner = {})
    {
        if (!is_record(bytes))
            return false;
        serial::Reader r(open_record(bytes, serial::layout_hash<T>()), std::move(owner));
        r.read(out);
        return true;
    }
}
