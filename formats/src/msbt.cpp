#include "formats/msbt.hpp"

#include "formats/byte_reader.hpp"

#include <cstring>
#include <vector>

namespace msbt
{
    const std::u16string* File::find(std::string_view label) const
    {
        const auto it = messages.find(std::string(label));
        return it != messages.end() ? &it->second : nullptr;
    }

    bool parse(std::span<const byte> data, File& out)
    {
        if (data.size() < 0x20 || std::memcmp(data.data(), "MsgStdBn", 8) != 0)
            return false;

        filesys::ByteReader r(data, true);
        r.seek(8);
        r.bigEndian = r.read<u16>() == 0xFEFF;
        r.skip(2);
        const u8 encoding = r.read<u8>();
        r.skip(1);
        const u16 sectionCount = r.read<u16>();
        if (encoding != 1)
            return false;

        std::vector<std::pair<std::string, u32>> labels;
        std::vector<std::u16string> texts;

        size_t at = 0x20;
        for (u16 s = 0; s < sectionCount && at + 0x10 <= data.size(); ++s)
        {
            r.seek(at);
            char magic[4];
            for (char& c : magic)
                c = char(r.read<u8>());
            const u32 size = r.read<u32>();
            const size_t body = at + 0x10;

            if (std::memcmp(magic, "LBL1", 4) == 0)
            {
                r.seek(body);
                const u32 groups = r.read<u32>();
                for (u32 g = 0; g < groups; ++g)
                {
                    r.seek(body + 4 + size_t(g) * 8);
                    const u32 count = r.read<u32>();
                    r.seek(body + r.read<u32>());
                    for (u32 i = 0; i < count; ++i)
                    {
                        const u8 length = r.read<u8>();
                        const char* name = reinterpret_cast<const char*>(r.read_array<byte>(length));
                        labels.emplace_back(std::string(name, length), r.read<u32>());
                    }
                }
            }
            else if (std::memcmp(magic, "TXT2", 4) == 0)
            {
                r.seek(body);
                const u32 count = r.read<u32>();
                std::vector<u32> offsets(count);
                for (u32& o : offsets)
                    o = r.read<u32>();
                for (u32 i = 0; i < count; ++i)
                {
                    const size_t begin = body + offsets[i];
                    const size_t end = i + 1 < count ? body + offsets[i + 1] : body + size;
                    std::u16string text;
                    r.seek(begin);
                    while (r.position() + 2 <= end)
                    {
                        const char16_t c = char16_t(r.read<u16>());
                        if (c == 0)
                            break;
                        text.push_back(c);
                        if (c != 0x0E || r.position() + 6 > end)
                            continue;
                        const u16 group = r.read<u16>();
                        const u16 type = r.read<u16>();
                        const u16 bytes = r.read<u16>();
                        text.push_back(char16_t(group));
                        text.push_back(char16_t(type));
                        text.push_back(char16_t(bytes));
                        for (u16 k = 0; k + 1 < bytes && r.position() + 2 <= end; k += 2)
                            text.push_back(char16_t(r.read<u16>()));
                        if ((bytes & 1) && r.position() + 1 <= end)
                            r.skip(1);
                    }
                    texts.push_back(std::move(text));
                }
            }

            at = (body + size + 15) & ~size_t(15);
        }

        for (auto& [name, index] : labels)
            if (index < texts.size())
                out.messages[name] = texts[index];
        return true;
    }
}