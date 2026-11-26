#pragma once
#include "core/types.hpp"

#include <span>
#include <unordered_map>
#include <vector>

namespace bffnt
{
    struct CharWidths
    {
        int left = 0;
        int glyphWidth = 0;
        int charWidth = 0;
    };

    struct Font
    {
        int height = 0, width = 0, ascent = 0, lineFeed = 0;
        u16 alterChar = 0;
        CharWidths defaultWidths;

        int cellWidth = 0, cellHeight = 0, baseline = 0;
        int cellsPerRow = 1, cellsPerColumn = 1;
        int sheetWidth = 0, sheetHeight = 0;
        bool srgb = false;
        bool alphaOnly = false;
        std::vector<std::vector<byte>> sheets;

        std::unordered_map<u32, u16> charMap;
        std::unordered_map<u16, CharWidths> widths;

        u16 glyph_index(u32 code) const;
        CharWidths char_widths(u16 index) const;
        int glyphs_per_sheet() const { return cellsPerRow * cellsPerColumn; }
    };

    bool parse(std::span<const byte> file, Font& out);
}