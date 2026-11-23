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

    r.read_array<byte>(0x6C);
    auto dataOffset = r.read_rel_offset();
    auto mipMapOffset = r.read_rel_offset();

    tex.data = r.slice(dataOffset, dataLength);

    return tex;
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
    data.mips.push_back(gx2::decode_rgba8(s.format, tex.width, tex.height, gx2::deswizzle(s, tex.data)));
    const std::string_view bytes(reinterpret_cast<const char*>(tex.data.data()), tex.data.size());
    data.cacheKey = tex.name + "#" + std::to_string(std::hash<std::string_view>{}(bytes));
    return data;
}
