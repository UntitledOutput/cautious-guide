#include "formats/yaz0.hpp"

#include <algorithm>
#include <cstring>
#include <span>
#include <stdexcept>
#include <vector>

std::vector<byte> yaz0_decompress(std::span<const byte> src)
{
    if (src.size() < 16 || std::memcmp(src.data(), "Yaz0", 4) != 0)
        throw std::runtime_error("not yaz0");

    const u32 size = u32(src[4]) << 24 | u32(src[5]) << 16 | u32(src[6]) << 8 | src[7];
    std::vector<byte> out(size);

    const byte* in = src.data() + 16;
    const byte* inEnd = src.data() + src.size();
    byte* dst = out.data();
    byte* const dstBegin = dst;
    byte* const dstEnd = dst + size;

    u32 group = 0, bits = 0;
    while (dst < dstEnd)
    {
        if (bits == 0)
        {
            if (in >= inEnd)
                throw std::runtime_error("yaz0 truncated");
            group = *in++;
            bits = 8;
        }
        --bits;

        if (group & (1u << bits))
        {
            if (in >= inEnd)
                throw std::runtime_error("yaz0 truncated");
            *dst++ = *in++;
            continue;
        }

        if (inEnd - in < 2)
            throw std::runtime_error("yaz0 truncated");
        const u32 b1 = in[0], b2 = in[1];
        in += 2;
        const size_t dist = ((b1 & 0x0F) << 8 | b2) + 1;
        size_t n = b1 >> 4;
        if (n == 0)
        {
            if (in >= inEnd)
                throw std::runtime_error("yaz0 truncated");
            n = size_t(*in++) + 0x12;
        }
        else
            n += 2;

        if (dist > size_t(dst - dstBegin))
            throw std::runtime_error("yaz0 back-reference before start");
        n = std::min(n, size_t(dstEnd - dst));

        const byte* from = dst - dist;
        if (dist >= n)
        {
            std::memcpy(dst, from, n);
            dst += n;
        }
        else
            while (n--)
                *dst++ = *from++;
    }
    return out;
}
