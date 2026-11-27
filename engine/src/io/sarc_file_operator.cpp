#include "io/sarc_file_operator.hpp"

#include "formats/sarc.hpp"

#include <memory>
#include <string>

std::unique_ptr<SarcArchive> SARCFileOperator::loadFilePtr(byte* data, int dataSize)
{
    return load_sarc({data, size_t(dataSize)});
}

void* SARCFileOperator::onFileBytes(byte* data, int dataSize) { return loadFilePtr(data, dataSize).release(); }

void* SARCFileOperator::onFileBytes(const std::string& path, byte* data, int dataSize)
{
    auto& slot = archives[path];
    slot = loadFilePtr(data, dataSize);
    slot->source = path;
    return slot.get();
}

void* SARCFileOperator::cached(const std::string& path)
{
    const auto it = archives.find(path);
    return it == archives.end() ? nullptr : it->second.get();
}
