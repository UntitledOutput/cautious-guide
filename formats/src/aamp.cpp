#include "formats/aamp.hpp"

#include "formats/byte_reader.hpp"

#include <cstring>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

namespace aamp
{
    namespace
    {
        struct Parser
        {
            filesys::ByteReader r;
            int depth = 0;

            void check_range(size_t at, size_t size) const
            {
                if (at > r.size() || r.size() - at < size)
                    throw std::runtime_error("aamp: block out of range");
            }

            Object object(size_t at)
            {
                Object o;
                const u32 size = r.peek<u32>(at);
                const u32 count = r.peek<u32>(at + 4);
                o.hash = r.peek<u32>(at + 8);
                check_range(at, size);

                const size_t end = at + size;
                size_t p = at + 16;
                o.params.reserve(count);
                for (u32 i = 0; i < count; ++i)
                {
                    if (p + 12 > end)
                        throw std::runtime_error("aamp: param past object end");
                    const u32 psize = r.peek<u32>(p);
                    if (psize < 12 || p + psize > end)
                        throw std::runtime_error("aamp: bad param size");

                    Param param;
                    param.type = ParamType(r.peek<u32>(p + 4));
                    param.hash = r.peek<u32>(p + 8);
                    const auto bytes = r.slice(p + 12, psize - 12);
                    param.raw.assign(bytes.begin(), bytes.end());
                    o.params.push_back(std::move(param));
                    p += psize;
                }
                return o;
            }

            List list(size_t at)
            {
                if (++depth > 64)
                    throw std::runtime_error("aamp: nesting too deep");

                List l;
                const u32 size = r.peek<u32>(at);
                l.hash = r.peek<u32>(at + 4);
                const u32 listCount = r.peek<u32>(at + 8);
                const u32 objectCount = r.peek<u32>(at + 12);
                check_range(at, size);

                size_t p = at + 16;
                l.lists.reserve(listCount);
                for (u32 i = 0; i < listCount; ++i)
                {
                    const u32 childSize = r.peek<u32>(p);
                    if (childSize < 16)
                        throw std::runtime_error("aamp: bad list size");
                    l.lists.push_back(list(p));
                    p += childSize;
                }

                l.objects.reserve(objectCount);
                for (u32 i = 0; i < objectCount; ++i)
                {
                    const u32 childSize = r.peek<u32>(p);
                    if (childSize < 16)
                        throw std::runtime_error("aamp: bad object size");
                    l.objects.push_back(object(p));
                    p += childSize;
                }

                --depth;
                return l;
            }
        };
    }

    float Param::component(size_t index) const
    {
        if (raw.size() < (index + 1) * 4)
            return 0.0f;
        float v;
        std::memcpy(&v, raw.data() + index * 4, 4);
        return v;
    }

    bool Param::as_bool() const { return !raw.empty() && raw[0] != 0; }

    int32_t Param::as_int() const
    {
        if (raw.size() < 4)
            return 0;
        int32_t v;
        std::memcpy(&v, raw.data(), 4);
        return v;
    }

    float Param::as_float() const { return component(0); }

    math::vec2 Param::as_vec2() const { return {component(0), component(1)}; }

    math::vec3 Param::as_vec3() const { return {component(0), component(1), component(2)}; }

    math::vec4 Param::as_vec4() const { return {component(0), component(1), component(2), component(3)}; }

    std::string Param::as_string() const
    {
        const auto* begin = reinterpret_cast<const char*>(raw.data());
        return {begin, strnlen(begin, raw.size())};
    }

    const Param* Object::find(u32 h) const
    {
        for (const auto& p : params)
            if (p.hash == h)
                return &p;
        return nullptr;
    }

    float Object::get_float(std::string_view name, float fallback) const
    {
        const Param* p = find(name);
        return p ? p->as_float() : fallback;
    }

    int32_t Object::get_int(std::string_view name, int32_t fallback) const
    {
        const Param* p = find(name);
        return p ? p->as_int() : fallback;
    }

    bool Object::get_bool(std::string_view name, bool fallback) const
    {
        const Param* p = find(name);
        return p ? p->as_bool() : fallback;
    }

    std::string Object::get_string(std::string_view name, std::string fallback) const
    {
        const Param* p = find(name);
        return p ? p->as_string() : fallback;
    }

    math::vec2 Object::get_vec2(std::string_view name, math::vec2 fallback) const
    {
        const Param* p = find(name);
        return p ? p->as_vec2() : fallback;
    }

    math::vec3 Object::get_vec3(std::string_view name, math::vec3 fallback) const
    {
        const Param* p = find(name);
        return p ? p->as_vec3() : fallback;
    }

    math::vec4 Object::get_vec4(std::string_view name, math::vec4 fallback) const
    {
        const Param* p = find(name);
        return p ? p->as_vec4() : fallback;
    }

    const List* List::list(u32 h) const
    {
        for (const auto& l : lists)
            if (l.hash == h)
                return &l;
        return nullptr;
    }

    const Object* List::object(u32 h) const
    {
        for (const auto& o : objects)
            if (o.hash == h)
                return &o;
        return nullptr;
    }

    File load(std::span<const byte> data)
    {
        if (data.size() < 0x18 || std::memcmp(data.data(), "AAMP", 4) != 0)
            throw std::runtime_error("aamp: bad magic");

        Parser p{filesys::ByteReader(data, false)};
        const u32 version = p.r.peek<u32>(4);
        if (version != 1)
            throw std::runtime_error("aamp: unsupported version " + std::to_string(version));

        const u32 typeLength = p.r.peek<u32>(0x14);
        File f;
        f.type = p.r.string_at(0x18);
        if (f.type.size() > typeLength)
            f.type.resize(typeLength);
        f.root = p.list(0x18 + typeLength);
        return f;
    }
}
