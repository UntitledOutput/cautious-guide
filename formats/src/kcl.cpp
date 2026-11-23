#include "formats/kcl.hpp"

#include "formats/byte_reader.hpp"
#include "formats/sarc.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <span>
#include <stdexcept>
#include <vector>

namespace
{
    void read_kcl_model(filesys::ByteReader& r, size_t base, KclFile& out)
    {
        r.seek(base);
        const size_t posAt = base + r.read<u32>();
        const size_t nrmAt = base + r.read<u32>();
        const size_t triAt = base + r.read<u32>();
        const size_t octAt = base + r.read<u32>();
        if (!(posAt <= nrmAt && nrmAt <= triAt && triAt <= octAt))
            throw std::runtime_error("kcl: model sections out of order");

        std::vector<math::vec3> pos((nrmAt - posAt) / 12);
        std::vector<math::vec3> nrm((triAt - nrmAt) / 12);
        r.seek(posAt);
        for (auto& p : pos)
            p = r.read_vec3();
        r.seek(nrmAt);
        for (auto& n : nrm)
            n = r.read_vec3();

        const size_t count = (octAt - triAt) / 20;
        out.positions.reserve(out.positions.size() + count * 3);
        out.indices.reserve(out.indices.size() + count * 3);
        out.attributes.reserve(out.attributes.size() + count);

        r.seek(triAt);
        for (size_t i = 0; i < count; ++i)
        {
            const float length = r.read<float>();
            const u16 pi = r.read<u16>();
            const u16 fi = r.read<u16>();
            const u16 ai = r.read<u16>();
            const u16 bi = r.read<u16>();
            const u16 ci = r.read<u16>();
            const u16 attribute = r.read<u16>();
            r.read<u32>();

            if (pi >= pos.size() || std::max({fi, ai, bi, ci}) >= nrm.size())
                throw std::runtime_error("kcl: triangle index out of range");

            const math::vec3 face = nrm[fi];
            const math::vec3 crossA = math::cross(nrm[ai], face);
            const math::vec3 crossB = math::cross(nrm[bi], face);
            const float dA = math::dot(crossA, nrm[ci]);
            const float dB = math::dot(crossB, nrm[ci]);
            if (std::abs(dA) < 1e-8f || std::abs(dB) < 1e-8f)
                continue;

            const math::vec3 a = pos[pi];
            const math::vec3 b = a + crossB * (length / dB);
            const math::vec3 c = a + crossA * (length / dA);

            const u32 first = u32(out.positions.size());
            out.positions.push_back(a);
            out.positions.push_back(b);
            out.positions.push_back(c);
            out.indices.push_back(first);
            out.indices.push_back(first + 1);
            out.indices.push_back(first + 2);
            out.attributes.push_back(attribute);
        }
    }
}

std::unique_ptr<KclFile> load_kcl(std::span<const byte> data)
{
    filesys::ByteReader r(data, true);
    if (r.read<u32>() != 0x02020000)
        throw std::runtime_error("kcl: only the wii u v2 format is supported");

    r.read<u32>();
    const size_t modelsAt = r.read<u32>();
    const u32 modelCount = r.read<u32>();

    auto kcl = std::make_unique<KclFile>();
    kcl->min = r.read_vec3();
    kcl->max = r.read_vec3();

    for (u32 m = 0; m < modelCount; ++m)
    {
        r.seek(modelsAt + size_t(m) * 4);
        read_kcl_model(r, r.read<u32>(), *kcl);
    }
    return kcl;
}

const KclFile* SarcFile::get_kcl() const
{
    if (!kcl)
        kcl = load_kcl(data);
    return kcl.get();
}
