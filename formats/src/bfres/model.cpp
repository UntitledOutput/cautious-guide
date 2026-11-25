#include "bfres/bfres_internal.hpp"
#include "formats/gx2.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

BfresFile::FvtxVertexBuffer load_vertex_buffer(filesys::ByteReader& r)
{
    auto buffer = BfresFile::FvtxVertexBuffer{};
    if (!r.magic("FVTX"))
        throw std::runtime_error("not FVTX");

    auto attributeCount = r.read<byte>();
    auto bufferCount = r.read<byte>();
    auto index = r.read<u16>();
    buffer.vertexCount = r.read<u32>();
    buffer.skinCount = u8(r.read<u32>() >> 24);

    auto attributeArrayOffset = r.read_rel_offset();
    auto attributeIndexGroupOffset = r.read_rel_offset();
    auto bufferArrayOffset = r.read_rel_offset();

    if (r.read<u32>() != 0)
    {
        throw std::runtime_error("padding not empty");
    }

    r.seek(bufferArrayOffset);
    for (int i = 0; i < bufferCount; ++i)
    {
        r.seek(bufferArrayOffset + size_t(i) * 0x18);

        BfresFile::FvtxVertexBuffer::FvtxVertexData dataBuffer{};
        r.read<u32>();
        const u32 size = r.read<u32>();
        r.read<u32>();
        dataBuffer.stride = r.read<u16>();
        r.read<u16>();
        r.read<u32>();
        const size_t dataOffset = r.read_rel_offset();

        if (size > 0 && dataOffset != 0)
            dataBuffer.data = r.slice(dataOffset, size);

        buffer.data.push_back(std::move(dataBuffer));
    }

    r.seek(attributeArrayOffset);
    for (int i = 0; i < attributeCount; ++i)
    {
        BfresFile::FvtxVertexBuffer::FvtxVertexAttribute a{};

        a.name = r.read_string_offset();

        u32 indexAndOffset = r.read<u32>();
        a.offset = indexAndOffset & 0x00FFFFFF;

        a.format = (BfresFile::FvtxVertexBuffer::FvtxVertexAttributeFormat)r.read<u32>();

        auto bufferIndex = byte(indexAndOffset >> 24);
        buffer.data[bufferIndex].attributes.push_back(a);
    }

    auto attributeIndexGroup = load_dictionary_at(r, attributeIndexGroupOffset);

    return buffer;
}

BfresFile::FSHP load_shape(filesys::ByteReader& r)
{
    BfresFile::FSHP shape{};

    if (!r.magic("FSHP"))
        throw std::runtime_error("not fshp");

    shape.name = r.read_string_offset();

    r.read<u32>();

    shape.index = r.read<u16>();
    shape.materialIndex = r.read<u16>();
    shape.boneIndex = r.read<u16>();
    shape.vertexBufferIndex = r.read<u16>();

    u16 skeletonIndexArrayCount = r.read<u16>();
    shape.vertexSkinCount = r.read<byte>();
    auto lodModelCount = r.read<byte>();
    r.read<byte>();
    r.read<byte>();
    auto visibilityNodeCount = r.read<u16>();
    r.read<float>();

    auto vertexBufferOffset = r.read_rel_offset();
    auto lodModelOffset = r.read_rel_offset();
    auto skeletonIndexArrayOffset = r.read_rel_offset();

    r.read<u32>();

    auto visibilityNodesOffset = r.read_rel_offset();
    auto visibilityRangesOffset = r.read_rel_offset();
    auto visibilityIndicesOffset = r.read_rel_offset();

    r.read<u32>();

    r.seek(lodModelOffset);
    for (int i = 0; i < lodModelCount; i++)
    {
        auto lodModel = bfrs::FSHP::FSHPLodModel{};

        if (r.read<u32>() != 4)
            throw std::runtime_error("fshp: only triangle lists are supported");
        const u32 indexFormat = r.read<u32>();

        lodModel.totalPointCount = r.read<u32>();
        lodModel.visibilityGroups = std::vector<bfrs::FSHP::FSHPVisibilityGroup>(r.read<u16>());

        r.read<u16>();
        auto visibilityGroupOffset = r.read_rel_offset();
        auto indexBufferOffset = r.read_rel_offset();
        lodModel.skipElements = r.read<u32>();

        auto pos = r.position();

        r.seek(visibilityGroupOffset);
        for (int j = 0; j < lodModel.visibilityGroups.size(); j++)
        {
            auto grp = bfrs::FSHP::FSHPVisibilityGroup{};

            grp.offset = r.read<u32>();
            grp.count = r.read<u32>();

            lodModel.visibilityGroups[j] = grp;
        }

        r.seek(indexBufferOffset);
        {
            r.read<u32>();
            auto indexBufferSize = r.read<u32>();

            r.read<u32>();
            r.read<u32>();
            r.read<u32>();
            auto dataOffset = r.read_rel_offset();

            auto indexBuffer = bfrs::FSHP::FSHPIndexBuffer{};

            r.seek(dataOffset);
            if (indexFormat == 4)
            {
                const auto idx = r.read_list<u16>(indexBufferSize / 2);
                indexBuffer.data.assign(idx.begin(), idx.end());
            }
            else if (indexFormat == 9)
                indexBuffer.data = r.read_list<u32>(indexBufferSize / 4);
            else
                throw std::runtime_error("fshp: unsupported index format " + std::to_string(indexFormat));

            lodModel.indexBuffer = indexBuffer;
        }

        r.seek(pos);

        shape.lodModels.push_back(lodModel);
    }

    r.seek(visibilityNodesOffset);
    for (int i = 0; i < visibilityNodeCount; i++)
    {
        auto visibilityNode = bfrs::FSHP::FSHPVisibilityNode{};

        visibilityNode.leftNodeIndex = r.read<u16>();
        visibilityNode.rightNodeIndex = r.read<u16>();

        r.read<u16>();
        auto siblingIndex = r.read<u16>();
        visibilityNode.visibilityGroupIndex = r.read<u16>();
        visibilityNode.visibilityGroups = std::vector<bfrs::FSHP::FSHPVisibilityGroup>(r.read<u16>());

        shape.visibilityNodes.push_back(visibilityNode);
    }

    r.seek(visibilityRangesOffset);
    for (int i = 0; i < visibilityNodeCount; i++)
    {
        auto& node = shape.visibilityNodes[i];
        for (size_t j = 0; j < node.visibilityGroups.size(); j++)
        {
            const size_t g = j + node.visibilityGroupIndex;
            if (shape.lodModels.empty() || g >= shape.lodModels[0].visibilityGroups.size())
                throw std::runtime_error("fshp: visibility group out of range");
            node.visibilityGroups[j] = shape.lodModels[0].visibilityGroups[g];
        }

        r.read_vec3();
        r.read_vec3();
    }

    r.seek(visibilityIndicesOffset);
    shape.visibilityIndices = r.read_list<u16>(visibilityNodeCount);

    r.seek(skeletonIndexArrayOffset);
    shape.skeletonOffsets = r.read_list<u16>(skeletonIndexArrayCount);

    return shape;
}

BfresFile::FMDL load_model(filesys::ByteReader& r)
{
    if (!r.magic("FMDL"))
    {
        throw std::runtime_error("not FMDL");
    }

    auto fmdl = BfresFile::FMDL{};

    fmdl.name = r.read_string_offset();
    auto path = r.read_string_offset();

    auto skeletonOffset = r.read_rel_offset();
    auto vertexBufferOffset = r.read_rel_offset();

    auto shapeDictionaryOffset = r.read_rel_offset();
    auto materialDictionaryOffset = r.read_rel_offset();
    auto userDataDictionaryOffset = r.read_rel_offset();

    auto vertexBufferCount = r.read<u16>();
    auto shapeCount = r.read<u16>();
    auto materialCount = r.read<u16>();
    auto userDataCount = r.read<u16>();

    auto vertexCount = r.read<u32>();

    r.read<u32>();

    r.seek(skeletonOffset);
    fmdl.skeleton = load_skeleton(r);

    r.seek(vertexBufferOffset);
    fmdl.vertexBuffers = std::vector<BfresFile::FvtxVertexBuffer>(vertexBufferCount);
    for (int i = 0; i < vertexBufferCount; ++i)
    {
        r.seek(vertexBufferOffset + size_t(i) * 0x20);
        fmdl.vertexBuffers[i] = load_vertex_buffer(r);
    }

    auto materialDictionary = load_dictionary_at(r, materialDictionaryOffset);
    fmdl.materials = std::vector<BfresFile::FMAT>(materialDictionary.nodes.size());
    for (int i = 0; i < materialDictionary.nodes.size(); ++i)
    {
        r.seek(materialDictionary.nodes[i].dataOffset);
        fmdl.materials[i] = load_material(r);
    }

    r.seek(shapeDictionaryOffset);
    auto shapeDictionary = load_dictionary_at(r, shapeDictionaryOffset);
    fmdl.shapes = std::vector<BfresFile::FSHP>(shapeDictionary.nodes.size());
    for (int i = 0; i < shapeDictionary.nodes.size(); ++i)
    {
        r.seek(shapeDictionary.nodes[i].dataOffset);
        fmdl.shapes[i] = load_shape(r);
    }

    return fmdl;
}

graphics::ModelData parse_model(bfrs::FMDL& mdl, BfresModel& model)
{
    graphics::ModelData data;

    for (size_t i = 0; i < mdl.skeleton.bones.size(); ++i)
    {
        const auto& bone = mdl.skeleton.bones[i];
        graphics::NodeData node;
        node.name = bone.name;
        node.parent = bone.parentIndex == 0xFFFF ? -1 : int(bone.parentIndex);
        if (node.parent >= int(i))
            throw std::runtime_error("fskl: bones aren't parent-first");
        node.translation = bone.position;
        node.rotation = bone.rotation;
        node.scale = bone.scale;
        data.nodes.push_back(std::move(node));
    }

    graphics::SkinData skin;
    for (size_t i = 0; i < mdl.skeleton.matrixToBone.size(); ++i)
    {
        const u16 b = mdl.skeleton.matrixToBone[i];
        if (b >= mdl.skeleton.bones.size())
            throw std::runtime_error("fskl: matrix references a missing bone");
        skin.joints.push_back(b);
        skin.inverseBind.push_back(i < mdl.skeleton.inverseMatrices.size() ? mdl.skeleton.inverseMatrices[i]
                                                                           : math::mat4::identity());
    }
    data.skins.push_back(std::move(skin));

    const u32 skinnedNode = u32(data.nodes.size());
    graphics::NodeData skinned;
    skinned.name = "__skinned";
    skinned.skin = 0;
    data.nodes.push_back(std::move(skinned));

    for (const bfrs::FSHP& shape : mdl.shapes)
    {
        if (shape.lodModels.empty() || shape.lodModels[0].indexBuffer.data.empty())
            throw std::runtime_error("fshp: no index data");
        if (shape.vertexBufferIndex >= mdl.vertexBuffers.size())
            throw std::runtime_error("fshp: vertex buffer index out of range");

        const auto& vb = mdl.vertexBuffers[shape.vertexBufferIndex];
        graphics::MeshData mesh;
        mesh.name = shape.name;
        mesh.indices = shape.lodModels[0].indexBuffer.data;
        mesh.positions = read_attribute<math::vec3>(vb, "_p0");
        mesh.normals = read_attribute<math::vec3>(vb, "_n0");
        mesh.tangents = read_attribute<math::vec4>(vb, "_t0");
        mesh.uvs[0] = read_attribute<math::vec2>(vb, "_u0");
        mesh.uvs[1] = read_attribute<math::vec2>(vb, "_u1");

        if (shape.materialIndex < mdl.materials.size())
        {
            const bfrs::FMAT& mat = mdl.materials[shape.materialIndex];
            const bool baked = std::any_of(mat.textureAttributeSelectors.begin(), mat.textureAttributeSelectors.end(),
                                           [](const auto& s) { return s.name == "_b0"; });
            if (!baked)
                mesh.uvs[1].clear();
            else
                for (const auto& p : mat.materialParameters)
                    if (p.name == "gsys_bake_st0")
                    {
                        const math::vec4 st = p.vector4Value;
                        for (auto& uv : mesh.uvs[1])
                            uv = {uv.x * st.x + st.z, uv.y * st.y + st.w};
                        break;
                    }
        }

        mesh.colors = read_attribute<math::vec4>(vb, "_c0");
        mesh.material = shape.materialIndex;
        mesh.visNode = int(shape.boneIndex);

        const u32 meshIndex = u32(data.meshes.size());

        if (shape.vertexSkinCount == 0)
        {
            if (shape.boneIndex >= mdl.skeleton.bones.size())
                throw std::runtime_error("fshp: bone index out of range");
            data.nodes[shape.boneIndex].meshes.push_back(meshIndex);
        }
        else
        {
            mesh.joints = read_attribute<std::array<u16, 4>>(vb, "_i0");
            mesh.weights = read_attribute<math::vec4>(vb, "_w0");
            if (mesh.joints.size() != mesh.positions.size())
                throw std::runtime_error("fshp: skinned shape is missing _i0");
            if (mesh.weights.empty())
                mesh.weights.assign(mesh.positions.size(), {1.0f, 0.0f, 0.0f, 0.0f});

            const u32 k = shape.vertexSkinCount;
            for (size_t v = 0; v < mesh.joints.size(); ++v)
            {
                auto& j = mesh.joints[v];
                auto& w = mesh.weights[v];
                if (k < 4)
                {
                    j[3] = 0;
                    w.w = 0.0f;
                }
                if (k < 3)
                {
                    j[2] = 0;
                    w.z = 0.0f;
                }
                if (k < 2)
                {
                    j[1] = 0;
                    w.y = 0.0f;
                    w.x = 1.0f;
                }
            }
            data.nodes[skinnedNode].meshes.push_back(meshIndex);
        }

        data.meshes.push_back(std::move(mesh));
    }

    std::unordered_map<std::string, u32> localTextures;
    for (const bfrs::FMAT& material : mdl.materials)
    {
        graphics::MaterialData m;
        m.name = material.name;
        m.shader = material.shaderControl.vertexShaderName + "_" + material.shaderControl.fragmentShaderName;

        const size_t pairs = std::min(material.textureSelectors.size(), material.textureAttributeSelectors.size());
        for (size_t i = 0; i < pairs; ++i)
        {
            const std::string& texName = material.textureSelectors[i].name;
            auto it = localTextures.find(texName);
            if (it == localTextures.end())
            {
                auto found = std::find_if(model.textures.begin(), model.textures.end(),
                                          [&](const graphics::TextureData& t) { return t.name == texName; });
                if (found == model.textures.end() || found->mips.empty())
                    continue;
                it = localTextures.emplace(texName, u32(data.textures.size())).first;
                data.textures.push_back(*found);
            }
            m.textures[material.textureAttributeSelectors[i].name] = it->second;
            if (texName.find("Stain") != std::string::npos || texName.ends_with("_2cl"))
                m.textures["_stain"] = it->second;
        }

        for (const auto& [shaderSampler, matSampler] : material.shaderControl.samplerAssign)
            if (auto it = m.textures.find(matSampler); it != m.textures.end())
            {
                const u32 idx = it->second;
                m.textures[shaderSampler] = idx;
            }

        using PT = BfresFile::FMAT::FmatMaterialParameterType;
        for (const auto& p : material.materialParameters)
        {
            switch (p.type)
            {
                case PT::Int32:
                    m.params[p.name] = p.intValue;
                    break;
                case PT::Single:
                    m.params[p.name] = p.singleValue;
                    break;
                case PT::Vector2F:
                    m.params[p.name] = p.vector2Value;
                    break;
                case PT::Vector3F:
                    m.params[p.name] = p.vector3Value;
                    break;
                case PT::Vector4F:
                    m.params[p.name] = p.vector4Value;
                    break;
                case PT::TexSrt:
                {
                    const float sx = p.texSrt[0], sy = p.texSrt[1], rot = p.texSrt[2], tx = p.texSrt[3],
                                ty = p.texSrt[4];
                    const float c = std::cos(rot), s = std::sin(rot);
                    m.params[p.name + "_r0"] = math::vec4{sx * c, -sy * s, tx, 0.0f};
                    m.params[p.name + "_r1"] = math::vec4{sx * s, sy * c, ty, 0.0f};
                    break;
                }
                default:
                    break;
            }
        }

        for (const auto& [name, value] : material.shaderControl.options)
        {
            int v = 0;
            if (std::from_chars(value.data(), value.data() + value.size(), v).ec == std::errc{})
                m.params[name] = v;
        }

        const auto& rs = material.renderState;
        const u32 mode = rs.flags & 3;
        m.state.blend = mode == 3 || (rs.colorControl & 0x100) != 0;
        m.state.depthWrite = (rs.depthControl & 0x4) != 0;
        m.state.cullBack = (rs.polygonControl & 0x2) != 0;
        m.params["alpha_test"] = int((rs.alphaControl & 0x8) != 0);

        for (const auto& p : material.renderParams)
            if (p.name == "gsys_pass" && !p.strings.empty() && p.strings[0] == "seal")
                m.state.decal = true;

        if (auto it = material.shaderControl.options.find("enable_color_buffer");
            it != material.shaderControl.options.end() && it->second == "1")
            m.state.sceneColor = true;

        data.materials.push_back(std::move(m));
    }

    return data;
}
