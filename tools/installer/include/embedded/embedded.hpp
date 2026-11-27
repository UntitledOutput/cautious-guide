#pragma once

#include <span>
#include <string_view>

struct EmbeddedFile
{
    std::string_view path;
    std::span<const unsigned char> data;
};

std::span<const unsigned char> embedded_file(std::string_view path);
std::span<const EmbeddedFile> embedded_files();
