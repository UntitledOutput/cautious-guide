#include "bfres/bfres_internal.hpp"
#include "formats/gx2.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <string>

float half_to_float(u16 h)
{
    const u32 sign = u32(h & 0x8000) << 16;
    u32 exp = (h >> 10) & 0x1F;
    u32 mant = h & 0x3FF;

    u32 bits;
    if (exp == 0)
    {
        if (mant == 0)
            bits = sign;
        else
        {
            exp = 127 - 15 + 1;
            while (!(mant & 0x400))
            {
                mant <<= 1;
                --exp;
            }
            mant &= 0x3FF;
            bits = sign | (exp << 23) | (mant << 13);
        }
    }
    else if (exp == 31)
        bits = sign | 0x7F800000 | (mant << 13);
    else
        bits = sign | ((exp + 127 - 15) << 23) | (mant << 13);

    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

float packed_ufloat(u32 v, u32 mantBits)
{
    const u32 exp = v >> mantBits;
    const u32 mant = v & ((1u << mantBits) - 1);
    if (exp == 0)
        return std::ldexp(float(mant) / float(1u << mantBits), -14);
    if (exp == 31)
        return mant ? NAN : INFINITY;
    return std::ldexp(1.0f + float(mant) / float(1u << mantBits), int(exp) - 15);
}

math::vec4 decode_attribute(filesys::ByteReader& r, BfresFile::FvtxVertexBuffer::FvtxVertexAttributeFormat format)
{
    const u32 f = u32(format);
    const u32 layout = f & 0xFF;
    const u32 kind = f >> 8;

    if (kind != 0x0 && kind != 0x1 && kind != 0x2 && kind != 0x3 && kind != 0x8 && kind != 0xA)
        throw std::runtime_error("unsupported vertex attribute format " + std::to_string(f));

    const bool isSigned = kind == 0x2 || kind == 0x3 || kind == 0xA;
    const bool normalized = kind == 0x0 || kind == 0x2;

    float out[4] = {0.0f, 0.0f, 0.0f, 1.0f};

    auto convert = [&](u32 raw, u32 bits) -> float
    {
        if (isSigned)
        {
            int64_t v = raw;
            if (raw & (1ull << (bits - 1)))
                v -= int64_t(1ull << bits);
            if (!normalized)
                return float(v);
            return std::max(float(v) / float((1ull << (bits - 1)) - 1), -1.0f);
        }
        if (!normalized)
            return float(raw);
        return float(raw) / float((1ull << bits) - 1);
    };

    switch (layout)
    {
        case 0x01:
        {
            const u32 v = r.read<u8>();
            out[0] = convert(v & 0xF, 4);
            out[1] = convert(v >> 4, 4);
            return {out[0], out[1], out[2], out[3]};
        }
        case 0x09:
        {
            const u32 v = r.read<u32>();
            out[0] = packed_ufloat(v & 0x7FF, 6);
            out[1] = packed_ufloat((v >> 11) & 0x7FF, 6);
            out[2] = packed_ufloat(v >> 22, 5);
            return {out[0], out[1], out[2], out[3]};
        }
        case 0x0B:
        {
            const u32 v = r.read<u32>();
            out[0] = convert(v & 0x3FF, 10);
            out[1] = convert((v >> 10) & 0x3FF, 10);
            out[2] = convert((v >> 20) & 0x3FF, 10);
            out[3] = convert(v >> 30, 2);
            return {out[0], out[1], out[2], out[3]};
        }
    }

    u32 count, bits;
    bool isFloat = false;
    switch (layout)
    {
        case 0x00:
            count = 1;
            bits = 8;
            break;
        case 0x02:
            count = 1;
            bits = 16;
            break;
        case 0x03:
            count = 1;
            bits = 16;
            isFloat = true;
            break;
        case 0x04:
            count = 2;
            bits = 8;
            break;
        case 0x05:
            count = 1;
            bits = 32;
            break;
        case 0x06:
            count = 1;
            bits = 32;
            isFloat = true;
            break;
        case 0x07:
            count = 2;
            bits = 16;
            break;
        case 0x08:
            count = 2;
            bits = 16;
            isFloat = true;
            break;
        case 0x0A:
            count = 4;
            bits = 8;
            break;
        case 0x0C:
            count = 2;
            bits = 32;
            break;
        case 0x0D:
            count = 2;
            bits = 32;
            isFloat = true;
            break;
        case 0x0E:
            count = 4;
            bits = 16;
            break;
        case 0x0F:
            count = 4;
            bits = 16;
            isFloat = true;
            break;
        case 0x10:
            count = 3;
            bits = 32;
            break;
        case 0x11:
            count = 3;
            bits = 32;
            isFloat = true;
            break;
        case 0x12:
            count = 4;
            bits = 32;
            break;
        case 0x13:
            count = 4;
            bits = 32;
            isFloat = true;
            break;
        default:
            throw std::runtime_error("unsupported vertex attribute format " + std::to_string(f));
    }

    for (u32 i = 0; i < count; ++i)
    {
        if (isFloat)
            out[i] = bits == 16 ? half_to_float(r.read<u16>()) : r.read<float>();
        else if (bits == 8)
            out[i] = convert(r.read<u8>(), 8);
        else if (bits == 16)
            out[i] = convert(r.read<u16>(), 16);
        else
            out[i] = convert(r.read<u32>(), 32);
    }

    return {out[0], out[1], out[2], out[3]};
}
