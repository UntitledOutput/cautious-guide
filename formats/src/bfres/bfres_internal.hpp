#pragma once

#include "formats/bfres/bfres_file.hpp"
#include "formats/byte_reader.hpp"
#include "graphics/model_data.hpp"

#include <array>
#include <string_view>
#include <unordered_map>
#include <vector>

using bfrs = BfresFile;

constexpr float anim_fps = 60.0f;

float half_to_float(u16 h);
float packed_ufloat(u32 v, u32 mantBits);
math::vec4 decode_attribute(filesys::ByteReader& r, BfresFile::FvtxVertexBuffer::FvtxVertexAttributeFormat format);
float sample_curve(const bfrs::FSKA::FSKAAnimCurve& c, float frame);
math::quat euler_zyx(float x, float y, float z);
BfresFile::Dictionary load_dictionary(filesys::ByteReader& r);
BfresFile::Dictionary load_dictionary_at(filesys::ByteReader& r, size_t offset);
BfresFile::FSKL load_skeleton(filesys::ByteReader& r);
BfresFile::FvtxVertexBuffer load_vertex_buffer(filesys::ByteReader& r);
BfresFile::FMAT load_material(filesys::ByteReader& r);
BfresFile::FSHP load_shape(filesys::ByteReader& r);
BfresFile::FMDL load_model(filesys::ByteReader& r);
graphics::ModelData parse_model(bfrs::FMDL& mdl, BfresModel& model);
bfrs::FTEX load_texture(filesys::ByteReader& r);
graphics::TextureData parse_texture(bfrs::FTEX& tex);
bfrs::FSKA::FSKAAnimCurve load_anim_curve(filesys::ByteReader& r);
BfresFile::FSKA load_skeletal_animation(filesys::ByteReader& r);
graphics::AnimationData parse_skeletal_animation(const bfrs::FSKA& fska, const bfrs::FSKL& skeleton,
                                                 const std::unordered_map<std::string_view, u32>& boneLookup);
BfresFile::FSHU load_shader_param_animation(filesys::ByteReader& r);
BfresFile::FTXP load_texture_pattern_animation(filesys::ByteReader& r);
BfresFile::FVIS load_visibility_animation(filesys::ByteReader& r);
BfresFile::FSCN load_scene_animation(filesys::ByteReader& r);

template <typename T>
T convert_attribute(const math::vec4& v);

template <>
inline math::vec4 convert_attribute(const math::vec4& v)
{
    return v;
}

template <>
inline math::vec3 convert_attribute(const math::vec4& v)
{
    return {v.x, v.y, v.z};
}

template <>
inline math::vec2 convert_attribute(const math::vec4& v)
{
    return {v.x, v.y};
}

template <>
inline float convert_attribute(const math::vec4& v)
{
    return v.x;
}

template <>
inline std::array<u16, 4> convert_attribute(const math::vec4& v)
{
    return {u16(std::lround(v.x)), u16(std::lround(v.y)), u16(std::lround(v.z)), u16(std::lround(v.w))};
}

template <typename T>
std::vector<T> read_attribute(const BfresFile::FvtxVertexBuffer& vb, std::string_view name)
{
    for (const auto& buf : vb.data)
        for (const auto& a : buf.attributes)
        {
            if (a.name != name)
                continue;

            filesys::ByteReader r(buf.data, true);
            std::vector<T> out;
            out.reserve(vb.vertexCount);
            for (u32 i = 0; i < vb.vertexCount; ++i)
            {
                r.seek(size_t(i) * buf.stride + a.offset);
                out.push_back(convert_attribute<T>(decode_attribute(r, a.format)));
            }
            return out;
        }
    return {};
}
