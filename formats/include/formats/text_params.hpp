#pragma once
#include "core/types.hpp"
#include "math/vector.hpp"

#include <span>
#include <string>
#include <string_view>
#include <vector>

struct TextParams
{
    struct Entry
    {
        std::string name;
        std::string path;
        std::vector<std::string> values;
    };

    std::vector<Entry> entries;

    const Entry* find(std::string_view name) const;
    float get_float(std::string_view name, float fallback = 0.0f) const;
    int32_t get_int(std::string_view name, int32_t fallback = 0) const;
    bool get_bool(std::string_view name, bool fallback = false) const;
    std::string get_string(std::string_view name, std::string fallback = {}) const;
    math::vec3 get_vec3(std::string_view name, math::vec3 fallback = {0, 0, 0}) const;
};

TextParams load_text_params(std::span<const byte> data);
