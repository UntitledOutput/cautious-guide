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

namespace
{
    u32 curve_frames(const bfrs::FSKA::FSKAAnimCurve& c)
    {
        return c.frames.empty() ? 0u : u32(std::ceil(c.frames.back()));
    }

    std::vector<float> bake_curve(const bfrs::FSKA::FSKAAnimCurve& c, u32 frames)
    {
        std::vector<float> out(size_t(frames) + 1);
        for (u32 f = 0; f <= frames; ++f)
            out[f] = sample_curve(c, float(f));
        return out;
    }

    int find_material(const bfrs::FMDL& mdl, const std::string& name)
    {
        for (size_t i = 0; i < mdl.materials.size(); ++i)
            if (mdl.materials[i].name == name)
                return int(i);
        return -1;
    }

    graphics::MaterialAnimData& material_anim(graphics::ModelData& data, const std::string& name)
    {
        for (auto& a : data.materialAnims)
            if (a.name == name)
                return a;
        data.materialAnims.push_back({});
        data.materialAnims.back().name = name;
        return data.materialAnims.back();
    }

    void add_param_anims(const std::vector<bfrs::FSHU>& anims, const bfrs::FMDL& mdl, graphics::ModelData& data)
    {
        for (const auto& a : anims)
        {
            u32 frames = a.frameCount;
            for (const auto& m : a.materials)
                for (const auto& c : m.curves)
                    frames = std::max(frames, curve_frames(c));

            graphics::MaterialAnimData* out = nullptr;
            for (const auto& m : a.materials)
            {
                const int mi = find_material(mdl, m.name);
                if (mi < 0)
                    continue;
                if (!out)
                {
                    out = &material_anim(data, a.name);
                    out->frameCount = std::max(out->frameCount, frames);
                    out->loop = out->loop || a.loops();
                }
                for (const auto& p : m.params)
                {
                    for (u32 k = 0; k < u32(p.floatCurves) + p.intCurves; ++k)
                    {
                        const u32 ci = p.beginCurve + k;
                        if (ci < m.curves.size())
                            out->params.push_back(
                                {u32(mi), p.name, m.curves[ci].target / 4, bake_curve(m.curves[ci], frames)});
                    }
                    for (u32 k = 0; k < p.constantCount; ++k)
                    {
                        const u32 ci = p.beginConstant + k;
                        if (ci < m.constants.size())
                            out->params.push_back(
                                {u32(mi), p.name, m.constants[ci].target / 4, {m.constants[ci].value}});
                    }
                }
            }
        }
    }

    void add_pattern_anims(const std::vector<bfrs::FTXP>& anims, const bfrs::FMDL& mdl, graphics::ModelData& data)
    {
        for (const auto& a : anims)
        {
            u32 frames = a.frameCount;
            for (const auto& m : a.materials)
                for (const auto& c : m.curves)
                    frames = std::max(frames, curve_frames(c));

            graphics::MaterialAnimData* out = nullptr;
            for (const auto& m : a.materials)
            {
                const int mi = find_material(mdl, m.name);
                if (mi < 0)
                    continue;
                if (!out)
                {
                    out = &material_anim(data, a.name);
                    out->frameCount = std::max(out->frameCount, frames);
                    out->loop = out->loop || a.loops();
                    out->textures = a.textures;
                }
                const auto& assign = mdl.materials[size_t(mi)].shaderControl.samplerAssign;
                for (size_t i = 0; i < m.patterns.size(); ++i)
                {
                    const auto& p = m.patterns[i];
                    graphics::MaterialAnimData::TextureTrack t;
                    t.material = u32(mi);
                    t.samplers.push_back(p.sampler);
                    for (const auto& [shaderSampler, matSampler] : assign)
                        if (matSampler == p.sampler && shaderSampler != p.sampler)
                            t.samplers.push_back(shaderSampler);
                    t.base = i < m.baseIndices.size() ? m.baseIndices[i] : u16(0);
                    if (p.curveIndex >= 0 && size_t(p.curveIndex) < m.curves.size())
                        for (float v : bake_curve(m.curves[size_t(p.curveIndex)], frames))
                            t.samples.push_back(u16(std::max(0.0f, std::round(v))));
                    else
                        t.samples.push_back(t.base);
                    out->patterns.push_back(std::move(t));
                }
            }
        }
    }

    void add_visibility_anims(const std::vector<bfrs::FVIS>& anims, const bfrs::FMDL& mdl, graphics::ModelData& data)
    {
        for (const auto& a : anims)
        {
            graphics::VisibilityAnimData out;
            out.name = a.name;
            out.loop = a.loops();
            out.frameCount = a.frameCount;
            for (const auto& c : a.curves)
                out.frameCount = std::max(out.frameCount, curve_frames(c));

            std::vector<int> curveFor(a.names.size(), -1);
            for (size_t c = 0; c < a.curves.size(); ++c)
                if (a.curves[c].target < curveFor.size())
                    curveFor[a.curves[c].target] = int(c);

            for (size_t i = 0; i < a.names.size(); ++i)
            {
                int bone = -1;
                for (size_t b = 0; b < mdl.skeleton.bones.size(); ++b)
                    if (mdl.skeleton.bones[b].name == a.names[i])
                    {
                        bone = int(b);
                        break;
                    }
                if (bone < 0)
                    continue;
                std::vector<u8> s;
                if (curveFor[i] >= 0)
                    for (float v : bake_curve(a.curves[size_t(curveFor[i])], out.frameCount))
                        s.push_back(v > 0.5f ? 1 : 0);
                else
                    s.push_back(i < a.base.size() && a.base[i] ? 1 : 0);
                out.nodes.push_back(u32(bone));
                out.samples.push_back(std::move(s));
            }
            if (!out.nodes.empty())
                data.visibilityAnims.push_back(std::move(out));
        }
    }

    void add_pattern_textures(const std::vector<bfrs::FTXP>& anims, const BfresModel& model, graphics::ModelData& data)
    {
        for (const auto& a : anims)
            for (const auto& name : a.textures)
            {
                if (std::any_of(data.textures.begin(), data.textures.end(),
                                [&](const auto& t) { return t.name == name; }))
                    continue;
                auto found = std::find_if(model.textures.begin(), model.textures.end(),
                                          [&](const auto& t) { return t.name == name; });
                if (found != model.textures.end() && !found->mips.empty())
                    data.textures.push_back(*found);
            }
    }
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
    for (const auto& a : texPatternAnims)
        for (const auto& t : a.textures)
            used.insert(t);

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
        add_pattern_textures(texPatternAnims, model, data);
        add_param_anims(shaderParamAnims, models[m], data);
        add_param_anims(texSrtAnims, models[m], data);
        add_pattern_anims(texPatternAnims, models[m], data);
        add_visibility_anims(boneVisibilityAnims, models[m], data);
        data.animations = std::move(animsPerModel[m]);
        model.models.push_back(std::move(data));
    }


    for (const auto& scene : sceneAnims)
        for (const auto& cam : scene.cameras)
            {
                graphics::CameraAnimData out;
                out.name = cam.name;
                out.frameCount = cam.frameCount;
                out.loop = cam.loops();
                out.euler = cam.euler();
                for (u32 t = 0; t < graphics::CameraAnimData::TrackCount; ++t)
                    out.tracks[t] = {cam.base[t]};
                for (const auto& c : cam.curves)
                {
                    const u32 track = c.target / 4;
                    if (track < graphics::CameraAnimData::TrackCount)
                        out.tracks[track] = bake_curve(c, std::max(cam.frameCount, curve_frames(c)));
                }
                model.cameraAnims.push_back(std::move(out));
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

    const auto load_all = [&](int dict, auto& out, auto loader)
    {
        out.resize(dictionaries[dict].nodes.size());
        for (size_t i = 0; i < out.size(); ++i)
        {
            r.seek(dictionaries[dict].nodes[i].dataOffset);
            out[i] = loader(r);
        }
    };
    load_all(3, bfres->shaderParamAnims, load_shader_param_animation);
    load_all(5, bfres->texSrtAnims, load_shader_param_animation);
    load_all(6, bfres->texPatternAnims, load_texture_pattern_animation);
    load_all(7, bfres->boneVisibilityAnims, load_visibility_animation);
    load_all(10, bfres->sceneAnims, load_scene_animation);

    return bfres;
}
