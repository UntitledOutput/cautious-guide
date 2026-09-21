#pragma once

#include "core/types.hpp"

#include <string>
#include <vector>

namespace filesys
{
    enum FileType
    {
        String,
        Binary
    };

    class FileOperator
    {
    public:
        FileOperator() {}

        virtual ~FileOperator() = default;
        FileOperator(const FileOperator&) = delete;
        FileOperator& operator=(const FileOperator&) = delete;

        std::vector<std::string> extensions;
        FileType operationType;
        void* enginePtr;

        virtual void* onFileString(std::string data) { return nullptr; }

        virtual void* onFileBytes(byte* data, int dataSize) { return nullptr; }

        virtual void* onFileBytes(const std::string& path, byte* data, int dataSize)
        {
            return onFileBytes(data, dataSize);
        }

        virtual void* onFilePath(const std::string& path) { return nullptr; }

        virtual void* cached(const std::string& path) { return nullptr; }

        virtual void release(const std::string& path) {}

        virtual void clear_cache() {}
    };
}
