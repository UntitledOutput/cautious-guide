#pragma once

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace util
{
    inline std::vector<std::string> split(const std::string& s, char delimiter)
    {
        std::vector<std::string> tokens;
        std::string token;
        std::istringstream stream(s);
        while (std::getline(stream, token, delimiter))
            tokens.push_back(token);
        return tokens;
    }

    inline bool parse_float(std::string_view text, float& out, size_t* consumed = nullptr)
    {
        char buf[64];
        const size_t n = std::min(text.size(), sizeof(buf) - 1);
        std::memcpy(buf, text.data(), n);
        buf[n] = '\0';

        char* end = nullptr;
        const float v = std::strtof(buf, &end);
        if (end == buf)
            return false;

        out = v;
        if (consumed)
            *consumed = size_t(end - buf);
        return true;
    }

    inline std::string u16_to_string(const std::u16string& u16_str) {
        return std::string(u16_str.begin(), u16_str.end());
    }
}
