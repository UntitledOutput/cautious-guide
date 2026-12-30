#include "io/mapped_file.hpp"

#include <filesystem>
#include <memory>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__SWITCH__)
#include <cstdio>
#include <cstdlib>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

using namespace filesys;

std::shared_ptr<const MappedFile> MappedFile::open(const std::string& path)
{
    std::shared_ptr<MappedFile> file(new MappedFile);
#ifdef _WIN32
    const HANDLE handle =
        CreateFileW(std::filesystem::path(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return nullptr;
    LARGE_INTEGER size{};
    if (GetFileSizeEx(handle, &size) && size.QuadPart > 0)
        file->mapping = CreateFileMappingW(handle, nullptr, PAGE_READONLY, 0, 0, nullptr);
    CloseHandle(handle);
    if (!file->mapping)
        return nullptr;
    file->view = static_cast<const byte*>(MapViewOfFile(file->mapping, FILE_MAP_READ, 0, 0, 0));
    file->length = size_t(size.QuadPart);
#elif defined(__SWITCH__)
    // homebrew can't map files so the whole thing is read instead
    FILE* in = std::fopen(path.c_str(), "rb");
    if (!in)
        return nullptr;

    // libnx already reads in big blocks
    std::setvbuf(in, nullptr, _IONBF, 0);
    std::fseek(in, 0, SEEK_END);
    const long size = std::ftell(in);
    std::fseek(in, 0, SEEK_SET);

    void* data = size > 0 ? std::malloc(size_t(size)) : nullptr;
    const bool complete = data && std::fread(data, 1, size_t(size), in) == size_t(size);
    std::fclose(in);
    if (!complete)
    {
        std::free(data);
        return nullptr;
    }

    file->view = static_cast<const byte*>(data);
    file->length = size_t(size);
#else
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0)
        return nullptr;
    struct stat info{};
    void* mapped = MAP_FAILED;
    if (fstat(fd, &info) == 0 && info.st_size > 0)
        mapped = mmap(nullptr, size_t(info.st_size), PROT_READ, MAP_PRIVATE, fd, 0);
    ::close(fd);
    if (mapped != MAP_FAILED)
    {
        file->view = static_cast<const byte*>(mapped);
        file->length = size_t(info.st_size);
    }
#endif
    return file->view ? file : nullptr;
}

MappedFile::~MappedFile()
{
#ifdef _WIN32
    if (view)
        UnmapViewOfFile(view);
    if (mapping)
        CloseHandle(mapping);
#elif defined(__SWITCH__)
    std::free(const_cast<byte*>(view));
#else
    if (view)
        munmap(const_cast<byte*>(view), length);
#endif
}

void filesys::prefault(std::span<const byte> bytes)
{
    constexpr size_t page = 4096;
    volatile byte sink = 0;
    for (size_t i = 0; i < bytes.size(); i += page)
        sink = bytes[i];
}
