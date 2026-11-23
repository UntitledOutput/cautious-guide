#include "bfres/bfres_internal.hpp"
#include "formats/gx2.hpp"

#include <stdexcept>
#include <vector>

BfresFile::FSKL load_skeleton(filesys::ByteReader& r)
{
    if (!r.magic("FSKL"))
        throw std::runtime_error("not FSKL");

    auto fskl = BfresFile::FSKL{};
    auto unk = r.read<u32>();

    auto boneCount = r.read<u16>();
    auto inverseIndexCount = r.read<u16>();
    auto extraIndexCount = r.read<u16>();

    unk = r.read<u16>();

    auto boneIndexGroupOffset = r.read_rel_offset();
    auto boneArrayOffset = r.read_rel_offset();
    auto inverseIndexArrayOffset = r.read_rel_offset();
    auto inverseMatrixArrayOffset = r.read_rel_offset();

    auto boneIndexGroup = load_dictionary_at(r, boneIndexGroupOffset);

    r.seek(boneArrayOffset);
    for (int i = 0; i < boneCount; ++i)
    {
        auto bone = BfresFile::FSKL::FsklBone{};
        bone.name = r.read_string_offset();

        bone.index = r.read<u16>();
        bone.parentIndex = r.read<u16>();
        bone.smoothMatrixIndex = r.read<u16>();
        bone.rigidMatrixIndex = r.read<u16>();
        bone.billboardIndex = r.read<u16>();
        r.read<u16>();
        const u32 flags = r.read<u32>();

        bone.scale = r.read_vec3();
        const math::vec4 rot = r.read_vec4();
        bone.rotation = (flags & 0x7000) == 0x1000
                            ? math::angle_axis(rot.z, {0, 0, 1}) * math::angle_axis(rot.y, {0, 1, 0}) *
                                  math::angle_axis(rot.x, {1, 0, 0})
                            : math::quat{rot.x, rot.y, rot.z, rot.w};
        bone.position = r.read_vec3();

        r.read<u32>();
        fskl.bones.push_back(bone);
    }

    r.seek(inverseIndexArrayOffset);
    auto inverseIndexArray = r.read_list<u16>(inverseIndexCount);
    auto extraIndexArray = r.read_list<u16>(extraIndexCount);

    r.seek(inverseMatrixArrayOffset);

    std::vector<math::mat4> inverseMatrices = std::vector<math::mat4>(inverseIndexCount);
    for (int i = 0; i < inverseIndexCount; ++i)
    {
        inverseMatrices[i] = r.read_mat3();
    }

    for (int i = 0; i < inverseIndexCount; ++i)
    {
        if (inverseIndexArray[i] >= fskl.bones.size())
            throw std::runtime_error("fskl: inverse index out of range");
        fskl.bones[inverseIndexArray[i]].inverseMatrix = inverseMatrices[i];
    }

    fskl.matrixToBone = inverseIndexArray;
    fskl.matrixToBone.insert(fskl.matrixToBone.end(), extraIndexArray.begin(), extraIndexArray.end());
    fskl.inverseMatrices = std::move(inverseMatrices);

    return fskl;
}
