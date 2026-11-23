#pragma once

#include <sstream>
#include <string>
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
}
