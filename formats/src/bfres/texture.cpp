#include "bfres/bfres_internal.hpp"
#include "formats/gx2.hpp"

#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>

bfrs::FTEX load_texture(filesys::ByteReader& r)
{
    bfrs::FTEX tex{};

    if (!r.magic("FTEX"))
        throw std::runtime_error("not ftex");

    tex.dimension = (BfresFile::SurfaceDim)r.read<u32>();
    tex.width = r.read<u32>();
    tex.height = r.read<u32>();
    tex.depth = r.read<u32>();

    tex.mipmapCount = r.read<u32>();
    tex.format = (bfrs::SurfaceFormat)r.read<u32>();
    tex.antiAliasMode = (bfrs::AntiAliasMode)r.read<u32>();
    tex.usage = (bfrs::SurfaceUse)r.read<u32>();

    auto dataLength = r.read<u32>();
    r.read<u32>();
    auto mipMapSize = r.read<u32>();
    r.read<u32>();

    tex.tileMode = (bfrs::TileMode)r.read<u32>();
    tex.swizzle = r.read<u32>();
    tex.alignment = r.read<u32>();
    tex.pitch = r.read<u32>();

    for (u32& m : tex.mipOffsets)
        m = r.read<u32>();
    r.read_list<u32>(4);
    tex.compSel = r.read<u32>();
    r.read_array<byte>(0x6C - 18 * 4);
    auto dataOffset = r.read_rel_offset();
    auto mipMapOffset = r.read_rel_offset();

    tex.data = r.slice(dataOffset, dataLength);

    if (mipMapOffset && mipMapSize)
        tex.mipData = r.slice(mipMapOffset, mipMapSize);

    return tex;
}

namespace
{
    void apply_comp_sel(std::vector<byte>& px, u32 compSel)
    {
        if (compSel == 0x00010203)
            return;
        const u8 sel[4] = {u8(compSel >> 24), u8(compSel >> 16), u8(compSel >> 8), u8(compSel)};
        for (size_t i = 0; i + 3 < px.size(); i += 4)
        {
            const byte src[4] = {px[i], px[i + 1], px[i + 2], px[i + 3]};
            for (int c = 0; c < 4; ++c)
                px[i + c] = sel[c] < 4 ? src[sel[c]] : sel[c] == 4 ? byte(0) : byte(255);
        }
    }
}

graphics::TextureData parse_texture(bfrs::FTEX& tex)
{
    if (tex.depth > 1)
        throw std::runtime_error("ftex: 3d/array/cube textures aren't supported yet: " + tex.name);

    const gx2::Surface s{tex.width, tex.height, u32(tex.format), u32(tex.tileMode), tex.swizzle, tex.pitch};

    graphics::TextureData data;
    data.name = tex.name;
    data.width = tex.width;
    data.height = tex.height;
    data.format = graphics::TextureFormat::RGBA8;
    data.srgb = (u32(tex.format) & 0x400) != 0;
    std::vector<byte> px = gx2::decode_rgba8(s.format, tex.width, tex.height, gx2::deswizzle(s, tex.data));
    apply_comp_sel(px, tex.compSel);
    data.mips.push_back(std::move(px));
    const std::string_view bytes(reinterpret_cast<const char*>(tex.data.data()), tex.data.size());
    data.cacheKey = tex.name + "#" + std::to_string(std::hash<std::string_view>{}(bytes));
    return data;
}
