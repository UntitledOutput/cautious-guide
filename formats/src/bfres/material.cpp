#include "bfres/bfres_internal.hpp"
#include "formats/gx2.hpp"

#include <bit>
#include <stdexcept>
#include <vector>

BfresFile::FMAT load_material(filesys::ByteReader& r)
{
    BfresFile::FMAT mat{};
    if (!r.magic("FMAT"))
        throw std::runtime_error("not fmat");

    mat.name = r.read_string_offset();

    r.read<u32>();
    auto index = r.read<u16>();

    auto renderParamCount = r.read<u16>();
    auto textureSelectorCount = r.read<byte>();
    auto textureAttributeSelectorCount = r.read<byte>();
    auto materialParameterCount = r.read<u16>();
    auto materialParameterDataSize = r.read<u32>();

    r.read<u32>();

    auto renderParamIndexGroupOffset = r.read_rel_offset();
    auto materialStructureOffset = r.read_rel_offset();
    auto shaderControlOffset = r.read_rel_offset();
    auto textureSelectorOffset = r.read_rel_offset();
    auto textureAttributeSelectorOffset = r.read_rel_offset();
    auto textureAttributeSelectorIndexGroupOffset = r.read_rel_offset();
    auto materialParameterOffset = r.read_rel_offset();
    auto materialParameterIndexGroupOffset = r.read_rel_offset();
    auto materialParameterDataOffset = r.read_rel_offset();
    auto shadowParameterIndexGroupOffset = r.read_rel_offset();
    r.read_rel_offset();

    auto renderParameterIndexGroup = load_dictionary_at(r, renderParamIndexGroupOffset);

    mat.renderParams = std::vector<BfresFile::FMAT::FMATRenderParameter>(renderParameterIndexGroup.nodes.size());
    for (int i = 0; i < renderParameterIndexGroup.nodes.size(); ++i)
    {
        r.seek(renderParameterIndexGroup.nodes[i].dataOffset);
        auto param = BfresFile::FMAT::FMATRenderParameter{};

        const u16 count = r.read<u16>();
        param.type = (BfresFile::FMAT::FmatRenderParameterType)r.read<byte>();
        r.read<byte>();
        param.name = r.read_string_offset();
        switch (u8(param.type))
        {
            case 0:
                param.ints = r.read_list<int32_t>(count);
                break;
            case 1:
                param.floats = r.read_list<float>(count);
                break;
            case 2:
                param.strings = r.read_string_list(count);
                break;
            default:
                throw std::runtime_error("unknown render info type");
        }

        mat.renderParams[i] = param;
    }

    r.seek(textureSelectorOffset);
    mat.textureSelectors = std::vector<BfresFile::FMAT::FMATTextureSelector>(textureSelectorCount);
    for (int i = 0; i < textureSelectorCount; ++i)
    {
        auto selector = BfresFile::FMAT::FMATTextureSelector{};
        selector.name = r.read_string_offset();
        selector.textureOffset = r.read_rel_offset();

        mat.textureSelectors[i] = selector;
    }

    r.seek(textureAttributeSelectorOffset);
    mat.textureAttributeSelectors =
        std::vector<BfresFile::FMAT::FMATTextureAttributeSelector>(textureAttributeSelectorCount);
    for (int i = 0; i < textureAttributeSelectorCount; ++i)
    {
        auto attributeSelector = BfresFile::FMAT::FMATTextureAttributeSelector{};

        r.read<byte>();
        r.read<byte>();
        r.read<byte>();
        r.read<byte>();
        r.read<char>();
        r.read<byte>();
        r.read<u16>();
        r.read<u32>();
        r.read<u32>();

        attributeSelector.name = r.read_string_offset();
        attributeSelector.index = r.read<byte>();

        r.read<byte>();
        r.read<u16>();
        mat.textureAttributeSelectors[i] = attributeSelector;
    }

    r.seek(materialParameterOffset);
    {
        mat.materialParameters = std::vector<BfresFile::FMAT::FMATMaterialParameter>(materialParameterCount);
        for (int i = 0; i < materialParameterCount; ++i)
        {
            auto parameter = BfresFile::FMAT::FMATMaterialParameter{};

            parameter.type = (BfresFile::FMAT::FmatMaterialParameterType)r.read<byte>();

            auto size = r.read<byte>();
            auto offset = r.read<u16>();

            r.read<u32>();
            r.read<u32>();

            auto index = r.read<u16>();
            auto repeatedIndex = r.read<u16>();

            parameter.name = r.read_string_offset();

            auto pos = r.position();
            r.seek(materialParameterDataOffset + offset);
            switch (parameter.type)
            {
                case BfresFile::FMAT::FmatMaterialParameterType::Int32:
                    parameter.intValue = r.read<int>();
                    break;
                case BfresFile::FMAT::FmatMaterialParameterType::Single:
                    parameter.singleValue = r.read<float>();
                    break;
                case BfresFile::FMAT::FmatMaterialParameterType::Vector2F:
                    parameter.vector2Value = r.read_vec2();
                    break;
                case BfresFile::FMAT::FmatMaterialParameterType::Vector3F:
                    parameter.vector3Value = r.read_vec3();
                    break;
                case BfresFile::FMAT::FmatMaterialParameterType::Vector4F:
                    parameter.vector4Value = r.read_vec4();
                    break;
                case BfresFile::FMAT::FmatMaterialParameterType::TexSrt:
                    parameter.texSrtMode = r.read<u32>();
                    for (float& f : parameter.texSrt)
                        f = r.read<float>();
                    break;
                default:
                    break;
            }
            r.seek(pos);
            mat.materialParameters[i] = parameter;
        }
    }

    r.seek(shaderControlOffset);
    {
        mat.shaderControl = {};

        mat.shaderControl.vertexShaderName = r.read_string_offset();
        mat.shaderControl.fragmentShaderName = r.read_string_offset();

        r.read<u32>();
        r.read<byte>();
        r.read<byte>();
        r.read<u16>();
        auto vertexShaderInputIndexGroupOffset = r.read_rel_offset();
        auto fragmentShaderInputIndexGroupOffset = r.read_rel_offset();
        auto parameterIndexGroupOffset = r.read_rel_offset();

        auto vtxShaderInputGroup = load_dictionary_at(r, vertexShaderInputIndexGroupOffset);

        for (auto& node : vtxShaderInputGroup.nodes)
            mat.shaderControl.vertexShaderInputs.push_back(node.name);

        auto frgShaderInputGroup = load_dictionary_at(r, fragmentShaderInputIndexGroupOffset);
        auto parameterInputGroup = load_dictionary_at(r, parameterIndexGroupOffset);

        for (auto& node : frgShaderInputGroup.nodes)
        {
            mat.shaderControl.fragmentShaderInputs.push_back(node.name);
            mat.shaderControl.samplerAssign[node.name] = r.string_at(node.dataOffset);
        }

        for (auto& node : parameterInputGroup.nodes)
        {
            mat.shaderControl.parameters.push_back(node.name);
            mat.shaderControl.options[node.name] = r.string_at(node.dataOffset);
        }
    }

    auto shadowInputGroup = load_dictionary_at(r, shadowParameterIndexGroupOffset);

    for (auto node : shadowInputGroup.nodes)
    {
        r.seek(node.dataOffset);

        auto param = BfresFile::FMAT::FMATShadowParameter{};
        param.name = r.read_string_offset();

        r.read<u16>();
        r.read<byte>();
        r.read<byte>();

        param.value = r.read<u32>();

        mat.shadowParameters.push_back(param);
    }

    if (materialStructureOffset)
    {
        const size_t back = r.position();
        r.seek(materialStructureOffset);
        mat.renderState.flags = r.read<u32>();
        mat.renderState.polygonControl = r.read<u32>();
        mat.renderState.depthControl = r.read<u32>();
        mat.renderState.alphaControl = r.read<u32>();
        mat.renderState.alphaRef = std::bit_cast<float>(r.read<u32>());
        mat.renderState.colorControl = r.read<u32>();
        mat.renderState.blendTarget = r.read<u32>();
        mat.renderState.blendControl = r.read<u32>();
        r.seek(back);
    }

    return mat;
}
