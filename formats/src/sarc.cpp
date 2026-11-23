#include "formats/sarc.hpp"

#include "formats/bfres/bfres_file.hpp"
#include "formats/byte_reader.hpp"
#include "formats/kcl.hpp"
#include "formats/yaz0.hpp"

#include <cstring>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    std::vector<SarcFile> sarc_read(std::span<const byte> src)
    {
        filesys::ByteReader r(src);
        if (!r.magic("SARC"))
            throw std::runtime_error("not sarc");

        r.bigEndian = r.peek<u16>(6) == 0xFFFE;
        const u16 headerSize = r.peek<u16>(4);

        r.seek(8);
        r.read<u32>();
        const u32 dataStart = r.read<u32>();

        r.seek(headerSize);
        if (!r.magic("SFAT"))
            throw std::runtime_error("sarc: missing SFAT");
        const u16 sfatSize = r.read<u16>();
        const u16 count = r.read<u16>();
        r.read<u32>();

        const size_t nodesAt = r.position();
        const size_t sfntAt = nodesAt + size_t(count) * 16;
        r.seek(sfntAt);
        if (!r.magic("SFNT"))
            throw std::runtime_error("sarc: missing SFNT");
        const size_t namesAt = sfntAt + r.read<u16>();

        std::vector<SarcFile> files;
        r.seek(nodesAt);
        for (u16 i = 0; i < count; ++i)
        {
            r.read<u32>();
            const u32 attrs = r.read<u32>();
            const u32 begin = r.read<u32>();
            const u32 end = r.read<u32>();

            SarcFile f;
            if (attrs >> 24)
                f.name = r.string_at(namesAt + size_t(attrs & 0xFFFF) * 4);
            if (end < begin)
                throw std::runtime_error("sarc: bad entry range");
            auto data = r.slice(dataStart + begin, end - begin);
            f.data = std::move(data);
            files.push_back(std::move(f));
        }
        (void)sfatSize;
        return files;
    }
}

std::unique_ptr<SarcArchive> load_sarc(std::span<const byte> src)
{
    auto archive = std::make_unique<SarcArchive>();
    if (src.size() >= 4 && std::memcmp(src.data(), "Yaz0", 4) == 0)
        archive->storage = yaz0_decompress(src);
    else
        archive->storage.assign(src.begin(), src.end());
    archive->files = sarc_read(archive->storage);
    return archive;
}

SarcFile::SarcFile() = default;
SarcFile::SarcFile(SarcFile&&) noexcept = default;
SarcFile& SarcFile::operator=(SarcFile&&) noexcept = default;
SarcFile::~SarcFile() = default;

const SarcArchive* SarcFile::get_archive() const
{
    if (!archive)
    {
        archive = load_sarc(data);
        archive->source = name;
    }
    return archive.get();
}

BfresFile* SarcFile::get_bfres() const
{
    if (!bfres)
        bfres = load_bfres(data);
    return bfres.get();
}

const SarcFile& SarcArchive::require(std::string_view name) const
{
    if (const SarcFile* f = find(name))
        return *f;
    throw std::runtime_error("missing " + std::string(name) + (source.empty() ? "" : " in " + source));
}

const SarcFile* SarcArchive::find(std::string_view name) const
{
    for (const auto& f : files)
        if (f.name == name)
            return &f;
    return nullptr;
}
