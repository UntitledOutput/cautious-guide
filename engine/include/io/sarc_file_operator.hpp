#pragma once
#include "formats/sarc.hpp"
#include "io/filesystem.hpp"

#include <memory>
#include <string>
#include <unordered_map>

class Engine;

class SARCFileOperator : public filesys::FileOperator
{
public:
    std::unique_ptr<SarcArchive> loadFilePtr(byte* data, int dataSize);

    void* onFileBytes(byte* data, int dataSize) override;
    void* onFileBytes(const std::string& path, byte* data, int dataSize) override;
    void* cached(const std::string& path) override;

    void release(const std::string& resolvedPath) override { archives.erase(resolvedPath); }

    void clear_cache() override { archives.clear(); }

    inline static std::unique_ptr<SARCFileOperator> initialize(Engine& e)
    {
        auto ptr = std::make_unique<SARCFileOperator>();
        ptr->enginePtr = &e;
        ptr->extensions = {".szs", ".pack"};
        ptr->operationType = filesys::Binary;
        return ptr;
    }

private:
    std::unordered_map<std::string, std::unique_ptr<SarcArchive>> archives;
};
