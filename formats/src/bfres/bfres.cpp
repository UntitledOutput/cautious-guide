#include "bfres/bfres_internal.hpp"
#include "formats/gx2.hpp"

#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

BfresFile::Dictionary load_dictionary(filesys::ByteReader& r)
{
    auto dictionary = BfresFile::Dictionary{};
    u32 size = r.read<u32>();
    u32 objectCount = r.read<u32>();
    for (int j = 0; j < objectCount + 1; ++j)
    {
        u32 bitPosition = r.read<u32>();
        u16 leftIndex = r.read<u16>();
        u16 rightIndex = r.read<u16>();
        auto name = r.read_string_offset();
        auto dataOffset = r.read_rel_offset();

        if (j == 0)
            continue;

        auto node = BfresFile::DictionaryNode{};
        node.dataOffset = dataOffset;
        node.name = name;
        dictionary.nodes.push_back(node);
    }
    return dictionary;
}

BfresFile::Dictionary load_dictionary_at(filesys::ByteReader& r, size_t offset)
{
    if (offset == 0)
        return {};
    r.seek(offset);
    return load_dictionary(r);
}

BfresModel BfresFile::parse(BfresFile* baseFile)
{
    BfresModel model{};

    auto& models = baseFile ? baseFile->models : this->models;
    auto& textures = baseFile ? baseFile->textures : this->textures;

    std::unordered_set<std::string> used;
    for (const auto& m : models)
        for (const auto& mat : m.materials)
            for (const auto& sel : mat.textureSelectors)
                used.insert(sel.name);

    for (auto& texture : textures)
        if (used.count(texture.name) || models.size() == 0)
            model.textures.push_back(parse_texture(texture));

    std::vector<std::unordered_map<std::string_view, u32>> boneLookups(models.size());
    for (size_t m = 0; m < models.size(); ++m)
        for (u32 b = 0; b < models[m].skeleton.bones.size(); ++b)
            boneLookups[m].emplace(models[m].skeleton.bones[b].name, b);

    std::vector<std::vector<graphics::AnimationData>> animsPerModel(models.size());
    for (const auto& fska : skeletalAnims)
    {
        size_t best = SIZE_MAX, bestMatches = 0;
        for (size_t m = 0; m < models.size(); ++m)
        {
            size_t matches = 0;
            for (const auto& boneAnim : fska.bones)
                matches += boneLookups[m].count(boneAnim.name);
            if (matches > bestMatches)
            {
                best = m;
                bestMatches = matches;
            }
        }
        if (best == SIZE_MAX)
            continue;

        graphics::AnimationData anim = parse_skeletal_animation(fska, models[best].skeleton, boneLookups[best]);
        if (!anim.channels.empty())
            animsPerModel[best].push_back(std::move(anim));
    }

    for (size_t m = 0; m < models.size(); ++m)
    {
        graphics::ModelData data = parse_model(models[m], model);
        data.animations = std::move(animsPerModel[m]);
        model.models.push_back(std::move(data));
    }

    return model;
}

std::unique_ptr<BfresFile> load_bfres(std::span<const byte> data)
{
    filesys::ByteReader r(data);
    if (!r.magic("FRES"))
        throw std::runtime_error("not bfres");

    byte version0 = r.read<byte>();
    byte version1 = r.read<byte>();
    byte version2 = r.read<byte>();
    byte version3 = r.read<byte>();

    r.bigEndian = r.read<u16>() == 0xFFFE;

    short headerSize = r.read<short>();
    u32 fileSize = r.read<u32>();
    u32 fileAlign = r.read<u32>();
    u32 fileNameOffset = r.read<u32>();

    u32 stringTblLen = r.read<u32>();
    u32 stringTblOffset = r.read<u32>();

    auto indexGroupOffsets = r.read_offset_array(12);
    auto indexGroupCounts = r.read_list<u16>(12);

    u32 unk0 = r.read<u32>();

    auto dictionaries = std::vector<BfresFile::Dictionary>(12);
    for (int i = 0; i < 12; ++i)
    {
        dictionaries[i] = load_dictionary_at(r, indexGroupOffsets[i]);
    }

    auto bfres = std::make_unique<BfresFile>();
    bfres->models.resize(dictionaries[0].nodes.size());
    for (size_t i = 0; i < dictionaries[0].nodes.size(); ++i)
    {
        r.seek(dictionaries[0].nodes[i].dataOffset);
        bfres->models[i] = load_model(r);
    }

    bfres->textures.resize(dictionaries[1].nodes.size());
    for (int i = 0; i < dictionaries[1].nodes.size(); ++i)
    {
        r.seek(dictionaries[1].nodes[i].dataOffset);
        bfres->textures[i] = load_texture(r);
        bfres->textures[i].name = dictionaries[1].nodes[i].name;
    }

    bfres->skeletalAnims.resize(dictionaries[2].nodes.size());
    for (int i = 0; i < dictionaries[2].nodes.size(); ++i)
    {
        r.seek(dictionaries[2].nodes[i].dataOffset);
        bfres->skeletalAnims[i] = load_skeletal_animation(r);
    }

    return bfres;
}
