#include "formats/byaml.hpp"

#include "core/strings.hpp"
#include "formats/byte_reader.hpp"

#include <cstring>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    enum : u8
    {
        node_string = 0xA0,
        node_array = 0xC0,
        node_hash = 0xC1,
        node_string_table = 0xC2,
        node_bool = 0xD0,
        node_int = 0xD1,
        node_float = 0xD2,
        node_uint = 0xD3,
        node_null = 0xFF
    };

    struct ByamlParser
    {
        filesys::ByteReader r;
        std::vector<std::string> keys;
        std::vector<std::string> strings;
        int depth = 0;

        std::vector<std::string> read_string_table(size_t at)
        {
            if (at == 0)
                return {};
            if (r.peek<u8>(at) != node_string_table)
                throw std::runtime_error("byaml: expected string table");
            const u32 count = r.peek<u32>(at) & 0xFFFFFF;
            std::vector<std::string> out(count);
            for (u32 i = 0; i < count; ++i)
                out[i] = r.string_at(at + r.peek<u32>(at + 4 + i * 4));
            return out;
        }

        ByamlNode value(u8 type, u32 raw)
        {
            ByamlNode n;
            switch (type)
            {
                case node_string:
                    if (raw >= strings.size())
                        throw std::runtime_error("byaml: string index out of range");
                    n.type = ByamlNode::Type::String;
                    n.s = strings[raw];
                    break;
                case node_bool:
                    n.type = ByamlNode::Type::Bool;
                    n.b = raw != 0;
                    break;
                case node_int:
                    n.type = ByamlNode::Type::Int;
                    n.i = int32_t(raw);
                    break;
                case node_uint:
                    n.type = ByamlNode::Type::UInt;
                    n.u = raw;
                    break;
                case node_float:
                    n.type = ByamlNode::Type::Float;
                    std::memcpy(&n.f, &raw, 4);
                    break;
                case node_array:
                case node_hash:
                    return container(raw);
                case node_null:
                    break;
                default:
                    throw std::runtime_error("byaml: unknown node type " + std::to_string(type));
            }
            return n;
        }

        ByamlNode container(size_t at)
        {
            if (++depth > 64)
                throw std::runtime_error("byaml: nesting too deep");

            ByamlNode n;
            const u8 type = r.peek<u8>(at);
            const u32 count = r.peek<u32>(at) & 0xFFFFFF;

            if (type == node_array)
            {
                n.type = ByamlNode::Type::Array;
                n.items.reserve(count);
                const size_t values = at + 4 + ((count + 3) & ~3u);
                for (u32 i = 0; i < count; ++i)
                    n.items.push_back(value(r.peek<u8>(at + 4 + i), r.peek<u32>(values + i * 4)));
            }
            else if (type == node_hash)
            {
                n.type = ByamlNode::Type::Hash;
                n.items.reserve(count);
                n.keys.reserve(count);
                for (u32 i = 0; i < count; ++i)
                {
                    const size_t e = at + 4 + i * 8;
                    const u32 head = r.peek<u32>(e);
                    const u32 key = head >> 8;
                    if (key >= keys.size())
                        throw std::runtime_error("byaml: key index out of range");
                    n.keys.push_back(keys[key]);
                    n.items.push_back(value(u8(head & 0xFF), r.peek<u32>(e + 4)));
                }
            }
            else
                throw std::runtime_error("byaml: expected array or hash");

            --depth;
            return n;
        }
    };
}

const ByamlNode& ByamlNode::null_node()
{
    static const ByamlNode n;
    return n;
}

const ByamlNode* ByamlNode::find(std::string_view key) const
{
    for (size_t i = 0; i < keys.size(); ++i)
        if (keys[i] == key)
            return &items[i];
    return nullptr;
}

const ByamlNode& ByamlNode::operator[](std::string_view key) const
{
    const ByamlNode* n = find(key);
    return n ? *n : null_node();
}

const ByamlNode& ByamlNode::operator[](size_t index) const { return index < items.size() ? items[index] : null_node(); }

bool ByamlNode::as_bool(bool fallback) const
{
    switch (type)
    {
        case Type::Bool:
            return b;
        case Type::Int:
            return i != 0;
        case Type::UInt:
            return u != 0;
        default:
            return fallback;
    }
}

int32_t ByamlNode::as_int(int32_t fallback) const
{
    switch (type)
    {
        case Type::Int:
            return i;
        case Type::UInt:
            return int32_t(u);
        case Type::Float:
            return int32_t(f);
        case Type::Bool:
            return b ? 1 : 0;
        default:
            return fallback;
    }
}

float ByamlNode::as_float(float fallback) const
{
    switch (type)
    {
        case Type::Float:
            return f;
        case Type::Int:
            return float(i);
        case Type::UInt:
            return float(u);
        default:
            return fallback;
    }
}

std::string_view ByamlNode::as_string(std::string_view fallback) const
{
    return type == Type::String ? std::string_view(s) : fallback;
}

math::vec3 ByamlNode::as_vec3(math::vec3 fallback) const
{
    if (type == Type::Hash)
        return {(*this)["X"].as_float(fallback.x), (*this)["Y"].as_float(fallback.y),
                (*this)["Z"].as_float(fallback.z)};

    if (type == Type::String)
    {
        math::vec3 out = fallback;
        std::string_view text = s;
        for (int c = 0; c < 3 && !text.empty(); ++c)
        {
            while (!text.empty() && (text.front() == ' ' || text.front() == ','))
                text.remove_prefix(1);
            float v = 0;
            size_t used = 0;
            if (!util::parse_float(text, v, &used))
                break;
            out[c] = v;
            text.remove_prefix(used);
        }
        return out;
    }
    return fallback;
}

ByamlNode load_byaml(std::span<const byte> data)
{
    if (data.size() < 16)
        throw std::runtime_error("byaml: file too small");

    const bool big = data[0] == 'B' && data[1] == 'Y';
    const bool little = data[0] == 'Y' && data[1] == 'B';
    if (!big && !little)
        throw std::runtime_error("byaml: bad magic");

    ByamlParser p{filesys::ByteReader(data, big), {}, {}, 0};
    const u16 version = p.r.peek<u16>(2);
    if (version != 1)
        throw std::runtime_error("byaml: unsupported version " + std::to_string(version));

    p.keys = p.read_string_table(p.r.peek<u32>(4));
    p.strings = p.read_string_table(p.r.peek<u32>(8));
    const u32 root = p.r.peek<u32>(12);
    return root == 0 ? ByamlNode{} : p.container(root);
}
