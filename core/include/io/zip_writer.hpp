#pragma once
#include "core/types.hpp"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace io
{
    class ZipWriter
    {
    public:
        void add(std::string_view name, std::span<const byte> data);
        void add(std::string_view name, std::string_view text);
        bool save(const std::string& path) const;

    private:
        struct Entry
        {
            std::string name;
            u32 crc = 0;
            u32 size = 0;
            u32 offset = 0;
        };

        std::vector<Entry> entries;
        std::vector<byte> body;
    };
}
