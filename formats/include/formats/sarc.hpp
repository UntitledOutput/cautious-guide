#pragma once

#include "core/types.hpp"
#include "formats/sarc.hpp"

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct BfresFile;
struct KclFile;
struct SarcArchive;

struct SarcFile
{
    std::string name;
    std::span<const byte> data;

    SarcFile();
    SarcFile(SarcFile&&) noexcept;
    SarcFile& operator=(SarcFile&&) noexcept;
    ~SarcFile();

    BfresFile* get_bfres() const;
    const KclFile* get_kcl() const;
    const SarcArchive* get_archive() const;

private:
    mutable std::unique_ptr<KclFile> kcl;
    mutable std::unique_ptr<BfresFile> bfres;
    mutable std::unique_ptr<SarcArchive> archive;
};

struct SarcArchive
{
    std::vector<byte> storage;
    std::vector<SarcFile> files;
    std::string source;
    const SarcFile& require(std::string_view name) const;

    SarcArchive() = default;
    SarcArchive(const SarcArchive&) = delete;
    SarcArchive& operator=(const SarcArchive&) = delete;

    const SarcFile* find(std::string_view name) const;
};

std::unique_ptr<SarcArchive> load_sarc(std::span<const byte> src);
