#pragma once
#include "core/types.hpp"
#include "math/vector.hpp"

#include <span>
#include <string>
#include <string_view>
#include <vector>

struct ByamlNode
{
    enum class Type : u8
    {
        Null,
        Bool,
        Int,
        UInt,
        Float,
        String,
        Array,
        Hash
    };

    Type type = Type::Null;
    bool b = false;
    int32_t i = 0;
    u32 u = 0;
    float f = 0.0f;
    std::string s;
    std::vector<std::string> keys;
    std::vector<ByamlNode> items;

    bool is_null() const { return type == Type::Null; }

    bool is_hash() const { return type == Type::Hash; }

    bool is_array() const { return type == Type::Array; }

    size_t size() const { return items.size(); }

    const ByamlNode* find(std::string_view key) const;
    const ByamlNode& operator[](std::string_view key) const;
    const ByamlNode& operator[](size_t index) const;

    bool as_bool(bool fallback = false) const;
    int32_t as_int(int32_t fallback = 0) const;
    float as_float(float fallback = 0.0f) const;
    std::string_view as_string(std::string_view fallback = {}) const;
    math::vec3 as_vec3(math::vec3 fallback = {0, 0, 0}) const;

    static const ByamlNode& null_node();
};

ByamlNode load_byaml(std::span<const byte> data);
