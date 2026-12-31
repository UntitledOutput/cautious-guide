#include "graphics/model.hpp"

#include "core/profiler.hpp"
#include "io/filesystem.hpp"
#include "io/logger.hpp"

#include <cfloat>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <filesystem>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace graphics;

namespace
{
    PixelFormat pixel_format(TextureFormat f)
    {
        switch (f)
        {
            case TextureFormat::R8:
                return PixelFormat::R8;
            case TextureFormat::RG8:
                return PixelFormat::RG8;
            case TextureFormat::RGB8:
                return PixelFormat::RGB8;
            case TextureFormat::RGBA8:
                return PixelFormat::RGBA8;
            case TextureFormat::BC1:
                return PixelFormat::BC1;
            case TextureFormat::BC2:
                return PixelFormat::BC2;
            case TextureFormat::BC3:
                return PixelFormat::BC3;
            case TextureFormat::BC4:
                return PixelFormat::BC4;
            case TextureFormat::BC5:
                return PixelFormat::BC5;
        }
        throw std::runtime_error("unknown texture format");
    }

    void generate_normals(std::vector<Vertex>& verts, std::span<const u32> idx)
    {
        for (size_t i = 0; i + 2 < idx.size(); i += 3)
        {
            Vertex& a = verts[idx[i]];
            Vertex& b = verts[idx[i + 1]];
            Vertex& c = verts[idx[i + 2]];
            math::vec3 n = cross(b.position - a.position, c.position - a.position);
            a.normal += n;
            b.normal += n;
            c.normal += n;
        }
        for (Vertex& v : verts)
            v.normal = dot(v.normal, v.normal) > 0.0f ? normalize(v.normal) : math::vec3{0.0f, 1.0f, 0.0f};
    }

    MeshHandle upload_mesh(RenderMgr& r, const MeshData& m)
    {
        const size_t n = m.positions.size();
        for (u32 i : m.indices)
            if (i >= n)
                throw std::runtime_error("mesh '" + m.name + "' has an index past its vertex count");

        std::vector<Vertex> verts(n);
        for (size_t i = 0; i < n; ++i)
            verts[i].position = m.positions[i];

        if (m.normals.size() == n)
            for (size_t i = 0; i < n; ++i)
                verts[i].normal = m.normals[i];
        else
            generate_normals(verts, m.indices);

        VertexFormat fmt = VertexFormat::Position | VertexFormat::Normal;
        if (m.uvs[0].size() == n)
        {
            fmt |= VertexFormat::UV0;
            for (size_t i = 0; i < n; ++i)
                verts[i].uv0 = m.uvs[0][i];
        }

        if (m.uvs[1].size() == n)
        {
            fmt |= VertexFormat::UV1;
            for (size_t i = 0; i < n; ++i)
                verts[i].uv1 = m.uvs[1][i];
        }

        if (const auto& paint = paint_uvs(m); paint.size() == n)
        {
            fmt |= VertexFormat::UV2;
            for (size_t i = 0; i < n; ++i)
                verts[i].uv2 = paint[i];
        }

        if (const auto& detail = m.uvs[detail_uv_set]; detail.size() == n)
        {
            fmt |= VertexFormat::UV3;
            for (size_t i = 0; i < n; ++i)
                verts[i].uv3 = detail[i];
        }

        if (m.colors.size() == n)
        {
            fmt |= VertexFormat::Color;
            const auto channel = [](float v) { return u8(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
            for (size_t i = 0; i < n; ++i)
            {
                const math::vec4& c = m.colors[i];
                verts[i].color[0] = channel(c.x);
                verts[i].color[1] = channel(c.y);
                verts[i].color[2] = channel(c.z);
                verts[i].color[3] = channel(c.w);
            }
        }

        if (m.tangents.size() == n)
        {
            fmt |= VertexFormat::Tangent;
            const auto channel = [](float v) { return u8(std::clamp(v, -1.0f, 1.0f) * 127.0f + 128.0f); };
            for (size_t i = 0; i < n; ++i)
            {
                const math::vec4& t = m.tangents[i];
                verts[i].tangent[0] = channel(t.x);
                verts[i].tangent[1] = channel(t.y);
                verts[i].tangent[2] = channel(t.z);
                verts[i].tangent[3] = channel(t.w < 0.0f ? -1.0f : 1.0f);
            }
        }

        if (m.joints.size() == n)
        {
            fmt |= VertexFormat::Joints;
            for (size_t i = 0; i < n; ++i)
                std::copy(std::begin(m.joints[i]), std::end(m.joints[i]), std::begin(verts[i].joints));
        }

        if (m.weights.size() == n)
        {
            fmt |= VertexFormat::Weights;
            for (size_t i = 0; i < n; ++i)
                verts[i].weights = m.weights[i];
        }

        return r.create_mesh({fmt, verts, m.indices});
    }
}

MeshHandle graphics::create_mesh(RenderMgr& r, const MeshData& m) { return upload_mesh(r, m); }

TextureHandle graphics::create_texture(RenderMgr& r, const TextureData& t, bool generateMips)
{
    TextureDescriptor d{int(t.width), int(t.height), t.mips.at(0), pixel_format(t.format), t.srgb};
    d.swizzle = t.swizzle;
    d.generate_mips = generateMips;
    if (t.mips.size() > 1 || is_compressed(d.format))
        d.levels = t.mips;
    return r.create_texture(d);
}

ModelHandle ModelCache::load(const std::string& path)
{
    const std::string key = std::filesystem::path(path).lexically_normal().generic_string();
    if (auto it = byPath.find(key); it != byPath.end())
        return it->second;

    if (!resolver)
        throw std::runtime_error("set a material resolver before loading models");

    assets.push_back(upload(key, read(key)));
    const ModelHandle h = ModelHandle(assets.size() - 1);
    byPath.emplace(key, h);
    settings = {};
    return h;
}

ModelHandle ModelCache::load(std::string key, std::span<const byte> data, std::string ext)
{
    if (!resolver)
        throw std::runtime_error("set a material resolver before loading models");

    if (auto it = byPath.find(key); it != byPath.end())
        return it->second;

    assets.push_back(upload(key, read(data, ext)));
    const ModelHandle h = ModelHandle(assets.size() - 1);
    byPath.emplace(key, h);
    settings = {};
    return h;
}

ModelHandle ModelCache::generate(std::string key, const ModelData& data)
{
    if (const ModelHandle cached = find_cached(key); cached != invalid_model)
        return cached;
    prof::Scope scope("model_upload");
    ModelAsset asset = upload(key, data);
    return store(std::move(key), std::move(asset));
}

ModelHandle ModelCache::generate(std::string key, ModelData&& data)
{
    if (const ModelHandle cached = find_cached(key); cached != invalid_model)
        return cached;
    prof::Scope scope("model_upload");
    ModelAsset asset = upload(key, data, &data);
    return store(std::move(key), std::move(asset));
}

ModelHandle ModelCache::store(std::string key, ModelAsset asset)
{
    asset.name = key;
    assets.push_back(std::move(asset));
    const ModelHandle h = ModelHandle(assets.size() - 1);
    std::lock_guard lock(preparedMutex);
    byPath.emplace(std::move(key), h);
    settings = {};
    return h;
}

std::optional<ModelData> ModelCache::take_prepared(const std::string& key)
{
    std::lock_guard lock(preparedMutex);
    const auto it = prepared.find(key);
    if (it == prepared.end())
        return std::nullopt;
    std::optional<ModelData> data(std::move(it->second));
    prepared.erase(it);
    preparing.erase(key);
    return data;
}

void ModelCache::drop_prepared()
{
    std::lock_guard lock(preparedMutex);
    for (const auto& [key, data] : prepared)
        preparing.erase(key);
    prepared.clear();
}

const ModelHandle ModelCache::find(std::string path)
{
    if (auto it = byPath.find(path); it != byPath.end())
        return it->second;

    throw std::runtime_error("no model with key " + path);
}

ModelHandle ModelCache::find_cached(const std::string& key) const
{
    const auto it = byPath.find(key);
    return it != byPath.end() ? it->second : invalid_model;
}

ModelData ModelCache::read(const std::string& path)
{
    std::string ext = std::filesystem::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });

    for (const auto& loader : loaders)
    {
        if (!loader->handles(ext))
            continue;

        LoadContext ctx;
        ctx.baseDir = std::filesystem::path(path).parent_path().string();
        ctx.read = [this](const std::string& p) { return fs.read_file(p); };
        return loader->load(fs.read_file(path), ctx);
    }
    throw std::runtime_error("no model loader for " + path);
}

ModelData ModelCache::read(std::span<const byte> data, std::string ext)
{
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    for (const auto& loader : loaders)
    {
        if (!loader->handles(ext))
            continue;

        LoadContext ctx;
        ctx.baseDir = "";
        ctx.read = [this](const std::string& p) { return fs.read_file(p); };
        return loader->load(data, ctx);
    }
    throw std::runtime_error("no model loader for " + ext);
}

ModelAsset ModelCache::upload(const std::string& key, const ModelData& data, ModelData* owned)
{
    if (!resolver)
        throw std::runtime_error("set a material resolver before loading models");
    for (size_t i = 0; i < data.nodes.size(); ++i)
    {
        if (data.nodes[i].parent >= int(i))
            throw std::runtime_error("model nodes aren't parent-first");
        for (u32 mi : data.nodes[i].meshes)
            if (mi >= data.meshes.size())
                throw std::runtime_error("node references a missing mesh");
    }
    for (const MeshData& m : data.meshes)
        if (m.material >= data.materials.size())
            throw std::runtime_error("mesh references a missing material");

    ModelAsset asset;

    std::vector<TextureHandle> textures;
    textures.reserve(data.textures.size());
    for (const TextureData& t : data.textures)
    {
        if (!t.cacheKey.empty())
            if (auto it = textureCache.find(t.cacheKey); it != textureCache.end())
            {
                textures.push_back(it->second);
                ++textureRefs[it->second];
                asset.ownedTextures.push_back(it->second);
                continue;
            }

        if (t.mips.empty() || t.width == 0 || t.height == 0)
        {
            textures.push_back(renderer.white_texture());
            continue;
        }

        const TextureHandle h = create_texture(renderer, t);
        if (!t.cacheKey.empty())
        {
            textureCache.emplace(t.cacheKey, h);
            textureKeys.emplace(h, t.cacheKey);
        }
        textureRefs[h] = 1;
        asset.ownedTextures.push_back(h);
        textures.push_back(h);
    }

    for (const MaterialData& m : data.materials)
        asset.materials.push_back(resolver(m, textures));

    for (size_t i = 0; i < data.textures.size(); ++i)
        asset.textureByName.emplace(data.textures[i].name, textures[i]);

    std::vector<MeshHandle> meshes;
    meshes.reserve(data.meshes.size());
    for (const MeshData& m : data.meshes)
    {
        meshes.push_back(upload_mesh(renderer, m));
    }
    asset.meshHandles = meshes;

    for (u32 ni = 0; ni < data.nodes.size(); ++ni)
        for (u32 mi : data.nodes[ni].meshes)
            asset.parts.push_back(
                {meshes[mi], data.meshes[mi].material, ni, data.nodes[ni].skin, data.meshes[mi].visNode});

    for (const SkinData& s : data.skins)
    {
        if (s.inverseBind.size() != s.joints.size())
            throw std::runtime_error("skin has mismatched inverse bind count");
        for (u32 j : s.joints)
            if (j >= data.nodes.size())
                throw std::runtime_error("skin references a missing joint node");
    }
    for (const NodeData& n : data.nodes)
        if (n.skin >= int(data.skins.size()))
            throw std::runtime_error("node references a missing skin");
    for (const auto& a : data.animations)
        for (const auto& c : a.channels)
            if (c.node >= data.nodes.size())
                throw std::runtime_error("animation targets a missing node");

    asset.nodes = data.nodes;
    asset.materialData = data.materials;
    asset.skins = data.skins;
    asset.restWorld.resize(asset.nodes.size());
    compute_node_world(asset.nodes, asset.restWorld);

    if (settings.keepCollisionGeometry)
        asset.collision = data.collision ? data.collision : build_collision_geometry(data, asset.restWorld);
    if (uploadHook)
        uploadHook(key, data, asset);
    asset.bounded = !asset.parts.empty();
    math::vec3 lo{FLT_MAX, FLT_MAX, FLT_MAX}, hi{-FLT_MAX, -FLT_MAX, -FLT_MAX};
    for (const auto& part : asset.parts)
    {
        const auto [partMin, partMax] = renderer.mesh_bounds(part.mesh);
        if (renderer.material_state(asset.materials[part.materialSlot]).background || partMin.x > partMax.x)
        {
            asset.bounded = false;
            break;
        }
        const math::mat4 place = part.skin >= 0 ? math::mat4::identity() : asset.restWorld[part.node];
        for (int corner = 0; corner < 8; ++corner)
        {
            const math::vec3 p = math::transform_point(place, {corner & 1 ? partMax.x : partMin.x,
                                                               corner & 2 ? partMax.y : partMin.y,
                                                               corner & 4 ? partMax.z : partMin.z});
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
            hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        }
    }
    if (asset.bounded)
    {
        asset.boundsMin = lo;
        asset.boundsMax = hi;
    }
    for (TextureHandle t : asset.ownedTextures)
        textureRefs.try_emplace(t, 1);
    if (owned)
    {
        asset.animations = std::move(owned->animations);
        asset.materialAnims = std::move(owned->materialAnims);
        asset.visibilityAnims = std::move(owned->visibilityAnims);
    }
    else
    {
        asset.animations = data.animations;
        asset.materialAnims = data.materialAnims;
        asset.visibilityAnims = data.visibilityAnims;
    }
    return asset;
}

void ModelCache::release(ModelHandle h)
{
    if (!alive(h))
        return;

    ModelAsset& asset = assets[h];
    for (MaterialHandle m : asset.materials)
        renderer.destroy_material(m);
    for (MeshHandle m : asset.meshHandles)
        renderer.destroy_mesh(m);
    for (BufferHandle b : asset.ownedBuffers)
        renderer.destroy_buffer(b);

    for (TextureHandle t : asset.ownedTextures)
    {
        auto ref = textureRefs.find(t);
        if (ref == textureRefs.end() || --ref->second > 0)
            continue;
        textureRefs.erase(ref);
        if (auto key = textureKeys.find(t); key != textureKeys.end())
        {
            textureCache.erase(key->second);
            textureKeys.erase(key);
        }
        renderer.destroy_texture(t);
    }

    std::lock_guard lock(preparedMutex);
    std::erase_if(byPath, [h](const auto& entry) { return entry.second == h; });
    asset = ModelAsset{};
    asset.released = true;
}

const std::vector<math::vec2>& graphics::paint_uvs(const MeshData& mesh)
{
    return mesh.uvs[paint_uv_set].empty() ? mesh.uvs[1] : mesh.uvs[paint_uv_set];
}

void graphics::compute_node_world(std::span<const NodeData> nodes, std::span<math::mat4> out)
{
    for (size_t i = 0; i < nodes.size(); ++i)
    {
        const NodeData& n = nodes[i];
        math::mat4 local = math::translate(n.translation) * math::to_mat4(n.rotation) * math::scale(n.scale);
        if (n.segmentScaleCompensate && n.parent >= 0)
        {
            const math::vec3 ps = nodes[size_t(n.parent)].scale;
            local = math::translate(n.translation) * math::scale(math::vec3{ps.x != 0.0f ? 1.0f / ps.x : 1.0f, ps.y != 0.0f ? 1.0f / ps.y : 1.0f, ps.z != 0.0f ? 1.0f / ps.z : 1.0f}) *
                    math::to_mat4(n.rotation) * math::scale(n.scale);
        }
        out[i] = n.parent < 0 ? local : out[size_t(n.parent)] * local;
    }
}

void graphics::submit_model(RenderMgr& r, const ModelAsset& model, const math::mat4& world,
                            std::span<const MaterialHandle> overrides, std::span<const math::mat4> pose,
                            bool castShadow, std::span<const u8> nodeVisible)
{
    const std::span<const math::mat4> nodes = pose.empty() ? std::span<const math::mat4>(model.restWorld) : pose;

    for (const auto& part : model.parts)
    {
        if (part.visNode >= 0 && size_t(part.visNode) < nodeVisible.size() && !nodeVisible[size_t(part.visNode)])
            continue;

        MaterialHandle mat = model.materials[part.materialSlot];
        if (part.materialSlot < overrides.size() && overrides[part.materialSlot] != invalid_material)
            mat = overrides[part.materialSlot];

        const RenderState source = r.material_state(model.materials[part.materialSlot]);
        if (source.shadowOnly && !r.shadow_pass())
            continue;

        DrawCall dc{};
        dc.mesh = part.mesh;
        dc.material = mat;
        dc.castShadow = castShadow;
        dc.shadowLayers = source.shadowLayers;
        if (part.skin >= 0)
        {
            const SkinData& skin = model.skins[size_t(part.skin)];
            std::vector<math::mat4> joints(skin.joints.size());
            for (size_t i = 0; i < joints.size(); ++i)
                joints[i] = nodes[skin.joints[i]] * skin.inverseBind[i];

            dc.jointOffset = r.push_joints(joints);
            dc.jointCount = u32(joints.size());
            dc.model = world;
        }
        else
        {
            dc.model = world * nodes[part.node];
        }

        r.submit_draw_call(dc);
    }
}
