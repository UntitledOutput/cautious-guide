#include "formats/bflim.hpp"

#include "formats/byte_reader.hpp"
#include "formats/gx2.hpp"

#include <algorithm>

namespace bflim
{
    namespace
    {
        enum class Channels
        {
            Rgba,
            Luminance,
            Alpha,
            LuminanceAlpha
        };

        struct Format
        {
            u32 gx2 = 0;
            Channels channels = Channels::Rgba;
            bool srgb = false;
        };

        bool lookup(u8 f, Format& out)
        {
            switch (f)
            {
                case 0: out = {0x01, Channels::Luminance}; return true;
                case 1: out = {0x01, Channels::Alpha}; return true;
                case 3: out = {0x07, Channels::LuminanceAlpha}; return true;
                case 9: out = {0x1A, Channels::Rgba}; return true;
                case 12: out = {0x31, Channels::Rgba}; return true;
                case 13: out = {0x32, Channels::Rgba}; return true;
                case 14: out = {0x33, Channels::Rgba}; return true;
                case 15: out = {0x34, Channels::Luminance}; return true;
                case 16: out = {0x34, Channels::Alpha}; return true;
                case 17: out = {0x35, Channels::LuminanceAlpha}; return true;
                case 20: out = {0x1A, Channels::Rgba, true}; return true;
                case 21: out = {0x31, Channels::Rgba, true}; return true;
                case 22: out = {0x32, Channels::Rgba, true}; return true;
                case 23: out = {0x33, Channels::Rgba, true}; return true;
                default: return false;
            }
        }

        u32 align(u32 v, u32 a) { return (v + a - 1) / a * a; }
    }

    bool decode(std::span<const byte> file, Image& out)
    {
        if (file.size() < 0x28)
            return false;

        filesys::ByteReader r(file, true);
        r.seek(file.size() - 0x28);
        if (!r.magic("FLIM"))
            return false;
        r.bigEndian = r.read<u16>() == 0xFEFF;
        r.skip(14);
        if (!r.magic("imag"))
            return false;
        r.skip(4);
        const u16 width = r.read<u16>();
        const u16 height = r.read<u16>();
        r.skip(2);
        const u8 formatId = r.read<u8>();
        const u8 tileSwizzle = r.read<u8>();
        const u32 imageSize = r.read<u32>();

        Format fmt;
        if (!lookup(formatId, fmt) || imageSize > file.size())
            return false;

        gx2::Surface s;
        s.width = width;
        s.height = height;
        s.format = fmt.gx2;
        s.tileMode = tileSwizzle & 0x1F;
        s.swizzle = u32(tileSwizzle >> 5) << 8;

        const bool bc = gx2::is_block_compressed(s.format);
        const u32 bytesPerElem = gx2::bits_per_element(s.format) / 8;
        const u32 ew = bc ? (width + 3) / 4 : width;
        s.pitch = s.tileMode >= 4 ? align(ew, std::max(32u, 128u / bytesPerElem)) : align(ew, 8);

        std::vector<byte> px = gx2::decode_rgba8(s.format, width, height, gx2::deswizzle(s, file.first(imageSize)));
        for (size_t i = 0; i < px.size(); i += 4)
        {
            byte* p = px.data() + i;
            switch (fmt.channels)
            {
                case Channels::Rgba:
                    break;
                case Channels::Luminance:
                    p[1] = p[2] = p[0];
                    p[3] = 255;
                    break;
                case Channels::Alpha:
                    p[3] = p[0];
                    p[0] = p[1] = p[2] = 255;
                    break;
                case Channels::LuminanceAlpha:
                    p[3] = p[1];
                    p[1] = p[2] = p[0];
                    break;
            }
        }

        out.width = width;
        out.height = height;
        out.srgb = fmt.srgb;
        out.rgba = std::move(px);
        return true;
    }
}