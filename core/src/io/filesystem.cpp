#include "io/filesystem.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <istream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "io/logger.hpp"

using namespace filesys;

void filesys::replace_file(const std::filesystem::path& from, const std::filesystem::path& to, std::error_code& ec)
{
#ifdef __SWITCH__
    std::filesystem::remove(to, ec);
#endif
    std::filesystem::rename(from, to, ec);
}

void filesys::replace_file(const std::filesystem::path& from, const std::filesystem::path& to)
{
    std::error_code ec;
    replace_file(from, to, ec);
    if (ec)
        throw std::filesystem::filesystem_error("couldn't replace a file", from, to, ec);
}

bool filesys::file_exists(const std::string& path)
{
    std::error_code ec;
#ifdef __SWITCH__
    // asking the sd card about one file can take several milliseconds
    static std::mutex mutex;
    static std::unordered_map<std::string, std::unordered_set<std::string>> folders;

    // sd cards dont care about upper and lower case
    const auto lower = [](std::string text)
    {
        for (char& c : text)
            if (c >= 'A' && c <= 'Z')
                c = char(c - 'A' + 'a');
        return text;
    };

    const size_t slash = path.rfind('/');
    if (slash == std::string::npos || slash + 1 == path.size())
        return std::filesystem::exists(path, ec);

    const std::string folder = path.substr(0, slash);
    std::lock_guard lock(mutex);
    const auto [it, added] = folders.try_emplace(lower(folder));
    if (added)
        for (std::filesystem::directory_iterator file(folder, ec), end; !ec && file != end; file.increment(ec))
            it->second.insert(lower(file->path().filename().string()));
    return it->second.contains(lower(path.substr(slash + 1)));
#else
    return std::filesystem::exists(path, ec);
#endif
}

FilesystemOperator::FilesystemOperator(FilesystemConfiguration&& cfg)
    : _cfg(std::move(cfg))
    , file_operators(std::move(_cfg.fileOperators))
{
    LOG(Debug) << "Current working directory: " << std::filesystem::current_path();
}

void FilesystemOperator::set_local_path(std::string directory) { _cfg.localPath = directory; }

void FilesystemOperator::register_file_operator(std::unique_ptr<FileOperator> operator_)
{
    std::lock_guard lock(cacheMutex);
    file_operators.push_back(std::move(operator_));
}

std::string filesys::FilesystemOperator::read_file_str(std::string path)
{
    path = convert_path(path);
    auto fs_path = std::filesystem::path(path);
    if (!std::filesystem::exists(fs_path))
        throw std::runtime_error("file does not exist: " + path);

    std::ifstream file(fs_path, std::ios::in);
    if (!file.is_open())
        throw std::runtime_error("failed to open file: " + path);

    std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    file.close();

    return content;
}

std::vector<byte> filesys::FilesystemOperator::read_file(std::string path)
{
    path = convert_path(path);
    std::ifstream file(std::filesystem::path(path), std::ios::binary | std::ios::ate);
    if (!file)
        throw std::runtime_error("failed to open file: " + path);

    std::vector<byte> data(size_t(file.tellg()));
    file.seekg(0);
    if (!data.empty() && !file.read(reinterpret_cast<char*>(data.data()), std::streamsize(data.size())))
        throw std::runtime_error("failed to read file: " + path);
    return data;
}

void* filesys::FilesystemOperator::read_file_auto(std::string path)
{
    std::lock_guard lock(cacheMutex);
    std::string resolved = convert_path(path);
    while (is_mod_file(resolved))
    {
        try
        {
            if (void* loaded = load_auto(resolved))
                return loaded;
            LOG(Warn) << "mods: couldn't use " << resolved << ", trying the next version of it";
        }
        catch (const std::exception& e)
        {
            LOG(Warn) << "mods: couldn't use " << resolved << ", trying the next version of it: " << e.what();
        }
        {
            std::lock_guard guard(rejectedMutex);
            rejectedFiles.insert(resolved);
        }
        const std::string next = convert_path(path);
        if (next == resolved)
            break;
        resolved = next;
    }
    return load_auto(resolved);
}

void* filesys::FilesystemOperator::load_auto(const std::string& path)
{
    auto& _operator = get_file_operator(std::filesystem::path(path).extension().string());

    if (void* hit = _operator.cached(path))
        return hit;
    if (is_mod_file(path))
        LOG(Info) << "mods: loading " << path;
    if (void* opened = _operator.onFilePath(path))
        return opened;

    if (_operator.operationType == FileType::String)
        return _operator.onFileString(read_file_str(path));

    auto bytes = read_file(path);
    return _operator.onFileBytes(path, bytes.data(), int(bytes.size()));
}

void* FilesystemOperator::process_file(byte* data, int dataSize, std::string ext)
{
    std::lock_guard lock(cacheMutex);
    if (!has_file_operator(ext))
        return nullptr;

    auto& _operator = get_file_operator(ext);
    if (_operator.operationType == FileType::String)
        return _operator.onFileString(std::string((char*)data, size_t(dataSize)));
    return _operator.onFileBytes(data, dataSize);
}

void FilesystemOperator::release_cached(std::string path)
{
    std::lock_guard lock(cacheMutex);
    path = convert_path(path);
    const std::string ext = std::filesystem::path(path).extension().string();
    if (has_file_operator(ext))
        get_file_operator(ext).release(path);
}

std::string FilesystemOperator::convert_path(std::string p)
{
    if (p.empty())
        return p;

    std::replace(p.begin(), p.end(), '\\', '/');
    if (p.substr(0, 3) == "G:/")
    {
        const std::string rel = p.substr(3);
        for (const auto& root : _cfg.modPaths)
            if (file_exists(root + rel) && !rejected(root + rel))
                return root + rel;
        return original_path(std::move(p));
    }
    return p;
}

std::string FilesystemOperator::original_path(std::string p) const
{
    std::replace(p.begin(), p.end(), '\\', '/');
    if (!p.starts_with("G:/"))
        return p;
    const std::string rel = p.substr(3);
    for (const auto& root : _cfg.overlayPaths)
        if (file_exists(root + rel))
            return root + rel;
    return _cfg.localPath + rel;
}

bool FilesystemOperator::is_mod_file(const std::string& path) const
{
    return std::ranges::any_of(_cfg.modPaths, [&](const std::string& root) { return path.starts_with(root); });
}

bool FilesystemOperator::rejected(const std::string& path)
{
    std::lock_guard guard(rejectedMutex);
    return rejectedFiles.contains(path);
}

FileOperator& filesys::FilesystemOperator::get_file_operator(std::string ext)
{
    for (auto& _operator : file_operators)
    {
        if ((std::ranges::find(_operator->extensions, ext) != _operator->extensions.end()))
            return *_operator;
    }
    throw std::runtime_error("no file operator found for extension: " + ext);
}

bool FilesystemOperator::has_file_operator(std::string ext)
{
    for (auto& _operator : file_operators)
    {
        if ((std::ranges::find(_operator->extensions, ext) != _operator->extensions.end()))
            return true;
    }
    return false;
}
