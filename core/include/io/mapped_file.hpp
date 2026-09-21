#pragma once

#include "core/types.hpp"

#include <memory>
#include <span>
#include <string>

namespace filesys
{
    class MappedFile
    {
    public:
        static std::shared_ptr<const MappedFile> open(const std::string& path);

        ~MappedFile();
        MappedFile(const MappedFile&) = delete;
        MappedFile& operator=(const MappedFile&) = delete;

        std::span<const byte> bytes() const { return {view, length}; }

    private:
        MappedFile() = default;

        const byte* view = nullptr;
        size_t length = 0;
        void* mapping = nullptr;
    };

    void prefault(std::span<const byte> bytes);
}
