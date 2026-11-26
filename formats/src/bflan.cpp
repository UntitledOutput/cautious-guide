#include "formats/bflan.hpp"

#include "formats/byte_reader.hpp"

#include <cstring>

namespace bflan
{
    namespace
    {
        constexpr size_t entry_name_size = 28;
        constexpr size_t group_name_size = 36;

        TagKind kind_of(const char* m)
        {
            if (std::memcmp(m, "FLPA", 4) == 0)
                return TagKind::PaneSrt;
            if (std::memcmp(m, "FLVI", 4) == 0)
                return TagKind::Visibility;
            if (std::memcmp(m, "FLVC", 4) == 0)
                return TagKind::VertexColor;
            if (std::memcmp(m, "FLMC", 4) == 0)
                return TagKind::MaterialColor;
            if (std::memcmp(m, "FLTS", 4) == 0)
                return TagKind::TextureSrt;
            if (std::memcmp(m, "FLTP", 4) == 0)
                return TagKind::TexturePattern;
            if (std::memcmp(m, "FLFS", 4) == 0)
                return TagKind::FontShadow;
            if (std::memcmp(m, "FLAC", 4) == 0)
                return TagKind::AlphaCompare;
            return TagKind::Other;
        }

        std::string fixed_string(const filesys::ByteReader& r, size_t at, size_t size)
        {
            std::string s = r.string_at(at);
            if (s.size() > size)
                s.resize(size);
            return s;
        }

        Tag read_tag(filesys::ByteReader& r, size_t at)
        {
            Tag t;
            char magic[4];
            r.seek(at);
            for (char& c : magic)
                c = char(r.read<u8>());
            t.kind = kind_of(magic);
            const u8 count = r.read<u8>();
            for (u8 i = 0; i < count; ++i)
            {
                r.seek(at + 8 + size_t(i) * 4);
                const size_t curveAt = at + r.read<u32>();
                r.seek(curveAt);
                Curve c;
                c.index = r.read<u8>();
                c.target = r.read<u8>();
                const u8 type = r.read<u8>();
                r.skip(1);
                const u16 keys = r.read<u16>();
                r.skip(2);
                const u32 keyOffset = r.read<u32>();
                c.step = type == 1;
                r.seek(curveAt + keyOffset);
                for (u16 k = 0; k < keys; ++k)
                {
                    Key key;
                    key.frame = r.read<float>();
                    if (c.step)
                    {
                        key.value = float(r.read<u16>());
                        r.skip(2);
                    }
                    else
                    {
                        key.value = r.read<float>();
                        key.slope = r.read<float>();
                    }
                    c.keys.push_back(key);
                }
                t.curves.push_back(std::move(c));
            }
            return t;
        }
    }

    float Curve::sample(float frame) const
    {
        if (keys.empty())
            return 0.0f;
        if (frame <= keys.front().frame)
            return keys.front().value;
        if (frame >= keys.back().frame)
            return keys.back().value;

        size_t i = 0;
        while (i + 1 < keys.size() && keys[i + 1].frame <= frame)
            ++i;
        const Key& a = keys[i];
        if (step || i + 1 >= keys.size())
            return a.value;
        const Key& b = keys[i + 1];
        const float dt = b.frame - a.frame;
        if (dt <= 0.0f)
            return b.value;
        const float t = (frame - a.frame) / dt;
        const float t2 = t * t, t3 = t2 * t;
        return a.value * (2 * t3 - 3 * t2 + 1) + b.value * (-2 * t3 + 3 * t2) +
               (a.slope * (t3 - 2 * t2 + t) + b.slope * (t3 - t2)) * dt;
    }

    bool parse(std::span<const byte> data, Animation& out)
    {
        filesys::ByteReader r(data, true);
        if (!r.magic("FLAN"))
            return false;
        r.bigEndian = r.read<u16>() == 0xFEFF;
        const u16 headerSize = r.read<u16>();
        r.skip(8);
        const u16 sectionCount = r.read<u16>();

        size_t at = headerSize;
        for (u16 s = 0; s < sectionCount && at + 8 <= data.size(); ++s)
        {
            const std::string magic = fixed_string(r, at, 4);
            r.seek(at + 4);
            const u32 size = r.read<u32>();

            if (magic == "pat1")
            {
                r.seek(at + 8);
                r.skip(2);
                const u16 groupCount = r.read<u16>();
                const u32 nameOffset = r.read<u32>();
                const u32 groupOffset = r.read<u32>();
                out.name = r.string_at(at + nameOffset);
                for (u16 g = 0; g < groupCount; ++g)
                    out.groups.push_back(fixed_string(r, at + groupOffset + size_t(g) * group_name_size, group_name_size));
            }
            else if (magic == "pai1")
            {
                r.seek(at + 8);
                out.frames = r.read<u16>();
                out.loop = r.read<u8>() != 0;
                r.skip(1);
                const u16 textureCount = r.read<u16>();
                const u16 entryCount = r.read<u16>();
                const u32 entryTable = r.read<u32>();

                const size_t textureTable = r.position();
                for (u16 t = 0; t < textureCount; ++t)
                {
                    r.seek(textureTable + size_t(t) * 4);
                    out.textures.push_back(r.string_at(textureTable + r.read<u32>()));
                }

                for (u16 e = 0; e < entryCount; ++e)
                {
                    r.seek(at + entryTable + size_t(e) * 4);
                    const size_t entryAt = at + r.read<u32>();
                    Entry entry;
                    entry.name = fixed_string(r, entryAt, entry_name_size);
                    r.seek(entryAt + entry_name_size);
                    const u8 tagCount = r.read<u8>();
                    entry.kind = EntryKind(r.read<u8>());
                    for (u8 t = 0; t < tagCount; ++t)
                    {
                        r.seek(entryAt + 32 + size_t(t) * 4);
                        entry.tags.push_back(read_tag(r, entryAt + r.read<u32>()));
                    }
                    out.entries.push_back(std::move(entry));
                }
            }

            if (size < 8)
                return false;
            at += size;
        }
        return true;
    }
}