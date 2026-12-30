#pragma once

#include "io/file_operator.hpp"

#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <unordered_set>
#include <vector>

namespace filesys
{
    struct FilesystemConfiguration
    {
        std::string localPath;
        std::vector<std::string> modPaths;
        std::vector<std::string> overlayPaths;
        std::vector<std::unique_ptr<FileOperator>> fileOperators;
    };

    // a plain rename fails on the Switch when the target already exists
    void replace_file(const std::filesystem::path& from, const std::filesystem::path& to, std::error_code& ec);
    void replace_file(const std::filesystem::path& from, const std::filesystem::path& to);

    // for files that dont change while the game runs because the Switch remembers what each folder has
    bool file_exists(const std::string& path);

    class FilesystemOperator
    {
    public:
        explicit FilesystemOperator(FilesystemConfiguration&& cfg);
        ~FilesystemOperator() = default;
        FilesystemOperator(const FilesystemOperator&) = delete;
        FilesystemOperator& operator=(const FilesystemOperator&) = delete;

        void set_local_path(std::string directory);
        void register_file_operator(std::unique_ptr<FileOperator> operator_);

        void add_overlay_path(std::string directory) { _cfg.overlayPaths.push_back(std::move(directory)); }

        std::string read_file_str(std::string path);
        std::vector<byte> read_file(std::string path);
        void* read_file_auto(std::string path);
        void* process_file(byte* data, int dataSize, std::string ext);
        void release_cached(std::string path);

        std::string resolve_path(std::string p) { return convert_path(std::move(p)); }

        std::vector<std::string> game_roots() const
        {
            std::vector<std::string> roots = _cfg.modPaths;
            roots.insert(roots.end(), _cfg.overlayPaths.begin(), _cfg.overlayPaths.end());
            roots.push_back(_cfg.localPath);
            return roots;
        }

        const std::vector<std::string>& mod_roots() const { return _cfg.modPaths; }
        bool is_mod_file(const std::string& path) const;
        std::string original_path(std::string p) const;

    private:
        std::string convert_path(std::string p);
        bool rejected(const std::string& path);
        void* load_auto(const std::string& path);
        FilesystemConfiguration _cfg;

        FileOperator& get_file_operator(std::string ext);
        bool has_file_operator(std::string ext);

        std::vector<std::unique_ptr<FileOperator>> file_operators;
        std::recursive_mutex cacheMutex;
        std::mutex rejectedMutex;
        std::unordered_set<std::string> rejectedFiles;
    };
}
