#include "formats/bffnt.hpp"

#include "formats/byte_reader.hpp"
#include "formats/gx2.hpp"

#include <algorithm>
#include <array>
#include <cstdint>

namespace bffnt
{
    namespace
    {
        enum class Channels
        {
            Rgba,
            Alpha,
            LuminanceAlpha
        };

        struct SheetFormat
        {
            u32 gx2 = 0;
            Channels channels = Channels::Rgba;
            bool srgb = false;
        };

        bool lookup(u16 f, SheetFormat& out)
        {
            switch (f & 0x7FFF)
            {
                case 0: out = {0x1A, Channels::Rgba}; return true;
                case 5: out = {0x07, Channels::LuminanceAlpha}; return true;
                case 8: out = {0x01, Channels::Alpha}; return true;
                case 9: out = {0x31, Channels::Rgba}; return true;
                case 10: out = {0x32, Channels::Rgba}; return true;
                case 11: out = {0x33, Channels::Rgba}; return true;
                case 12: out = {0x34, Channels::Alpha}; return true;
                case 13: out = {0x35, Channels::LuminanceAlpha}; return true;
                case 14: out = {0x1A, Channels::Rgba, true}; return true;
                case 15: out = {0x31, Channels::Rgba, true}; return true;
                case 16: out = {0x32, Channels::Rgba, true}; return true;
                case 17: out = {0x33, Channels::Rgba, true}; return true;
                default: return false;
            }
        }

        u32 align(u32 v, u32 a) { return (v + a - 1) / a * a; }

        std::vector<std::vector<byte>> decode_sheets(const SheetFormat& fmt, u32 w, u32 h, u32 count,
                                                     std::span<const byte> data)
        {
            gx2::Surface s;
            s.width = w;
            s.height = h;
            s.format = fmt.gx2;
            s.tileMode = 4;
            const bool bc = gx2::is_block_compressed(s.format);
            const u32 bytesPerElem = gx2::bits_per_element(s.format) / 8;
            s.pitch = align(bc ? (w + 3) / 4 : w, std::max(32u, 128u / bytesPerElem));

            const std::array<u32, 13> noMips{};
            auto levels = gx2::decode_array_rgba8(s, count, 1, data, {}, noMips);
            std::vector<std::vector<byte>> sheets = levels.empty() ? std::vector<std::vector<byte>>{} : std::move(levels[0]);

            const size_t row = size_t(w) * 4;
            for (auto& px : sheets)
            {
                for (size_t i = 0; i < px.size(); i += 4)
                {
                    byte* p = px.data() + i;
                    if (fmt.channels == Channels::Alpha)
                    {
                        p[3] = p[0];
                        p[0] = p[1] = p[2] = 255;
                    }
                    else if (fmt.channels == Channels::LuminanceAlpha)
                    {
                        p[3] = p[1];
                        p[1] = p[2] = p[0];
                    }
                }
                std::vector<byte> flipped(px.size());
                for (u32 y = 0; y < h; ++y)
                    std::copy_n(px.data() + size_t(h - 1 - y) * row, row, flipped.data() + size_t(y) * row);
                px = std::move(flipped);
            }
            return sheets;
        }
    }

    u16 Font::glyph_index(u32 code) const
    {
        const auto it = charMap.find(code);
        return it != charMap.end() ? it->second : alterChar;
    }

    CharWidths Font::char_widths(u16 index) const
    {
        const auto it = widths.find(index);
        return it != widths.end() ? it->second : defaultWidths;
    }

    bool parse(std::span<const byte> file, Font& out)
    {
        filesys::ByteReader r(file, true);
        if (!r.magic("FFNT"))
            return false;
        r.bigEndian = r.read<u16>() == 0xFEFF;
        const u16 headerSize = r.read<u16>();

        r.seek(headerSize);
        if (!r.magic("FINF"))
            return false;
        r.skip(4);
        r.skip(1);
        out.height = r.read<u8>();
        out.width = r.read<u8>();
        out.ascent = r.read<u8>();
        out.lineFeed = r.read<u16>();
        out.alterChar = r.read<u16>();
        out.defaultWidths.left = r.read<std::int8_t>();
        out.defaultWidths.glyphWidth = r.read<u8>();
        out.defaultWidths.charWidth = r.read<std::int8_t>();
        r.skip(1);
        const u32 tglp = r.read<u32>();
        u32 cwdh = r.read<u32>();
        u32 cmap = r.read<u32>();

        r.seek(tglp);
        out.cellWidth = r.read<u8>();
        out.cellHeight = r.read<u8>();
        const u8 sheetCount = r.read<u8>();
        r.skip(1);
        const u32 sheetSize = r.read<u32>();
        out.baseline = r.read<u16>();
        const u16 format = r.read<u16>();
        out.cellsPerRow = std::max<int>(1, r.read<u16>());
        out.cellsPerColumn = std::max<int>(1, r.read<u16>());
        out.sheetWidth = r.read<u16>();
        out.sheetHeight = r.read<u16>();
        const u32 sheetData = r.read<u32>();

        SheetFormat fmt;
        if (!lookup(format, fmt))
            return false;
        out.srgb = fmt.srgb;
        out.alphaOnly = fmt.channels == Channels::Alpha;
        out.sheets = decode_sheets(fmt, u32(out.sheetWidth), u32(out.sheetHeight), sheetCount,
                                   r.slice(sheetData, size_t(sheetSize) * sheetCount));

        while (cwdh)
        {
            r.seek(cwdh);
            const u16 first = r.read<u16>();
            const u16 last = r.read<u16>();
            cwdh = r.read<u32>();
            for (u32 i = first; i <= last; ++i)
            {
                CharWidths w;
                w.left = r.read<std::int8_t>();
                w.glyphWidth = r.read<u8>();
                w.charWidth = r.read<std::int8_t>();
                out.widths[u16(i)] = w;
            }
        }

        while (cmap)
        {
            r.seek(cmap);
            const u16 first = r.read<u16>();
            const u16 last = r.read<u16>();
            const u16 method = r.read<u16>();
            r.skip(2);
            cmap = r.read<u32>();
            if (method == 0)
            {
                const u16 offset = r.read<u16>();
                for (u32 c = first; c <= last; ++c)
                    out.charMap[c] = u16(c - first + offset);
            }
            else if (method == 1)
            {
                for (u32 c = first; c <= last; ++c)
                {
                    const u16 index = r.read<u16>();
                    if (index != 0xFFFF)
                        out.charMap[c] = index;
                }
            }
            else if (method == 2)
            {
                const u16 count = r.read<u16>();
                for (u16 i = 0; i < count; ++i)
                {
                    const u16 code = r.read<u16>();
                    out.charMap[code] = r.read<u16>();
                }
            }
        }
        return true;
    }
}