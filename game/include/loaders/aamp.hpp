#pragma once
#include <array>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "core/util.hpp"
#include "math/vector.hpp"

namespace aamp
{
    constexpr std::array<u32, 256> make_crc_table()
    {
        std::array<u32, 256> t{};
        for (u32 i = 0; i < 256; ++i)
        {
            u32 c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }

    inline constexpr std::array<u32, 256> crc_table = make_crc_table();

    constexpr u32 crc32(std::string_view s)
    {
        u32 c = 0xFFFFFFFFu;
        for (char ch : s)
            c = crc_table[(c ^ u8(ch)) & 0xFF] ^ (c >> 8);
        return c ^ 0xFFFFFFFFu;
    }

    enum class ParamType : u32
    {
        Bool = 0,
        Float = 1,
        Int = 2,
        Vec2 = 3,
        Vec3 = 4,
        Vec4 = 5,
        Color = 6,
        String = 7,
        StringLong = 8,
    };

    struct Param
    {
        u32 hash = 0;
        ParamType type = ParamType::Bool;
        std::vector<byte> raw;

        bool as_bool() const;
        int32_t as_int() const;
        float as_float() const;
        math::vec2 as_vec2() const;
        math::vec3 as_vec3() const;
        math::vec4 as_vec4() const;
        std::string as_string() const;
        float component(size_t index) const;
        size_t float_count() const { return raw.size() / 4; }
    };

    struct Object
    {
        u32 hash = 0;
        std::vector<Param> params;

        const Param* find(u32 hash) const;
        const Param* find(std::string_view name) const { return find(crc32(name)); }

        float get_float(std::string_view name, float fallback = 0.0f) const;
        int32_t get_int(std::string_view name, int32_t fallback = 0) const;
        bool get_bool(std::string_view name, bool fallback = false) const;
        std::string get_string(std::string_view name, std::string fallback = {}) const;
        math::vec2 get_vec2(std::string_view name, math::vec2 fallback = {0, 0}) const;
        math::vec3 get_vec3(std::string_view name, math::vec3 fallback = {0, 0, 0}) const;
        math::vec4 get_vec4(std::string_view name, math::vec4 fallback = {0, 0, 0, 0}) const;
    };

    struct List
    {
        u32 hash = 0;
        std::vector<List> lists;
        std::vector<Object> objects;

        const List* list(u32 hash) const;
        const List* list(std::string_view name) const { return list(crc32(name)); }
        const List* list(size_t index) const { return list(crc32(std::to_string(index))); }

        const Object* object(u32 hash) const;
        const Object* object(std::string_view name) const { return object(crc32(name)); }
        const Object* object(size_t index) const { return object(crc32(std::to_string(index))); }
    };

    struct File
    {
        std::string type;
        List root;
    };

    File load(std::span<const byte> data);
} // namespace aamp
