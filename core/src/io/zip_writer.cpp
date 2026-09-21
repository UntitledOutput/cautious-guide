#include "io/zip_writer.hpp"

#include <array>
#include <fstream>

namespace
{
    constexpr u16 zip_version = 20;
    constexpr u16 utf8_names = 0x800;
    constexpr u16 no_date = 0x21;

    u32 crc32(std::span<const byte> data)
    {
        static const std::array<u32, 256> table = []
        {
            std::array<u32, 256> t{};
            for (u32 i = 0; i < 256; ++i)
            {
                u32 c = i;
                for (int k = 0; k < 8; ++k)
                    c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
                t[i] = c;
            }
            return t;
        }();
        u32 crc = 0xFFFFFFFFu;
        for (const byte b : data)
            crc = table[(crc ^ u32(b)) & 0xFF] ^ (crc >> 8);
        return ~crc;
    }

    void put16(std::vector<byte>& out, u16 v)
    {
        out.push_back(byte(v & 0xFF));
        out.push_back(byte(v >> 8));
    }

    void put32(std::vector<byte>& out, u32 v)
    {
        put16(out, u16(v & 0xFFFF));
        put16(out, u16(v >> 16));
    }

    void put_text(std::vector<byte>& out, std::string_view text)
    {
        const auto* p = reinterpret_cast<const byte*>(text.data());
        out.insert(out.end(), p, p + text.size());
    }
}

void io::ZipWriter::add(std::string_view name, std::span<const byte> data)
{
    const Entry e{std::string(name), crc32(data), u32(data.size()), u32(body.size())};
    put32(body, 0x04034b50u);
    for (const u16 v : {zip_version, utf8_names, u16(0), u16(0), no_date})
        put16(body, v);
    for (const u32 v : {e.crc, e.size, e.size})
        put32(body, v);
    put16(body, u16(e.name.size()));
    put16(body, 0);
    put_text(body, e.name);
    body.insert(body.end(), data.begin(), data.end());
    entries.push_back(e);
}

void io::ZipWriter::add(std::string_view name, std::string_view text)
{
    add(name, std::span<const byte>(reinterpret_cast<const byte*>(text.data()), text.size()));
}

bool io::ZipWriter::save(const std::string& path) const
{
    std::vector<byte> tail;
    for (const Entry& e : entries)
    {
        put32(tail, 0x02014b50u);
        for (const u16 v : {zip_version, zip_version, utf8_names, u16(0), u16(0), no_date})
            put16(tail, v);
        for (const u32 v : {e.crc, e.size, e.size})
            put32(tail, v);
        for (const u16 v : {u16(e.name.size()), u16(0), u16(0), u16(0), u16(0)})
            put16(tail, v);
        put32(tail, 0);
        put32(tail, e.offset);
        put_text(tail, e.name);
    }
    const u32 directory = u32(tail.size());
    put32(tail, 0x06054b50u);
    for (const u16 v : {u16(0), u16(0), u16(entries.size()), u16(entries.size())})
        put16(tail, v);
    put32(tail, directory);
    put32(tail, u32(body.size()));
    put16(tail, 0);

    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(body.data()), std::streamsize(body.size()));
    out.write(reinterpret_cast<const char*>(tail.data()), std::streamsize(tail.size()));
    return bool(out);
}
