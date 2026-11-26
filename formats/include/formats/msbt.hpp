#pragma once
#include "core/types.hpp"

#include <span>
#include <string>
#include <string_view>
#include <unordered_map>

namespace msbt
{
    struct File
    {
        std::unordered_map<std::string, std::u16string> messages;

        const std::u16string* find(std::string_view label) const;
    };

    bool parse(std::span<const byte> data, File& out);
}