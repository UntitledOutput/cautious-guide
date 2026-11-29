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

namespace
{
    template <class F>
    void raster_uv_triangles(const MeshData& mesh, int grid, F&& texel)
    {
        const auto& uv = mesh.uvs[1];
        for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3)
        {
            const math::vec2 a = uv[mesh.indices[t]], b = uv[mesh.indices[t + 1]], c = uv[mesh.indices[t + 2]];
            const float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
            if (std::fabs(area) < 1e-12f)
                continue;
            const int x0 = std::max(0, int(std::floor(std::min({a.x, b.x, c.x}) * grid)));
            const int x1 = std::min(grid, int(std::ceil(std::max({a.x, b.x, c.x}) * grid)));
            const int y0 = std::max(0, int(std::floor(std::min({a.y, b.y, c.y}) * grid)));
            const int y1 = std::min(grid, int(std::ceil(std::max({a.y, b.y, c.y}) * grid)));
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x)
                {
                    const float px = (float(x) + 0.5f) / float(grid), py = (float(y) + 0.5f) / float(grid);
                    const float w0 = ((b.x - px) * (c.y - py) - (c.x - px) * (b.y - py)) / area;
                    const float w1 = ((c.x - px) * (a.y - py) - (a.x - px) * (c.y - py)) / area;
                    if (w0 >= 0.0f && w1 >= 0.0f && w0 + w1 <= 1.0f)
                        texel(size_t(y) * size_t(grid) + size_t(x), t / 3);
                }
        }
    }

    struct PaintRect
    {
        size_t mesh = 0;
        math::vec2 lo{}, hi{};
        int facing = 4;
        float w = 0.0f, h = 0.0f;
        math::vec2 origin{};
    };

    bool shelf_pack(std::vector<PaintRect>& rects, float scale, float pad)
    {
        float x = pad, y = pad, row = 0.0f;
        for (PaintRect& r : rects)
        {
            const float w = r.w * scale, h = r.h * scale;
            if (w > 1.0f - 2.0f * pad)
                return false;
            if (x + w > 1.0f - pad)
            {
                y += row + pad;
                x = pad;
                row = 0.0f;
            }
            r.origin = {x, y};
            x += w + pad;
            row = std::max(row, h);
        }
        return y + row <= 1.0f - pad;
    }
}

namespace
{
    int paint_facing(math::vec3 n)
    {
        const float ax = std::fabs(n.x), ay = std::fabs(n.y), az = std::fabs(n.z);
        if (ay >= ax && ay >= az)
            return n.y >= 0.0f ? 4 : 5;
        if (ax >= az)
            return n.x >= 0.0f ? 0 : 1;
        return n.z >= 0.0f ? 2 : 3;
    }

    math::vec2 paint_project(math::vec3 p, int facing)
    {
        if (facing >= 4)
            return {p.x, p.z};
        return facing < 2 ? math::vec2{p.z, p.y} : math::vec2{p.x, p.y};
    }
}

namespace
{
    bool material_flag(const ModelData& data, const MeshData& mesh, const char* name, bool fallback)
    {
        if (mesh.material >= data.materials.size())
            return fallback;
        const auto& params = data.materials[mesh.material].params;
        const auto it = params.find(name);
        const int* v = it != params.end() ? std::get_if<int>(&it->second) : nullptr;
        return v ? *v != 0 : fallback;
    }

    struct FloorTop
    {
        static constexpr int grid = 512;
        static constexpr float clearance = 16.0f;
        float extent;
        std::vector<float> height = std::vector<float>(size_t(grid) * grid, -std::numeric_limits<float>::max());

        template <typename F>
        void cells(const math::vec3& a, const math::vec3& b, const math::vec3& c, F&& f) const
        {
            const float area = (b.x - a.x) * (c.z - a.z) - (c.x - a.x) * (b.z - a.z);
            if (area == 0.0f)
                return;
            const float step = 2.0f * extent / float(grid);
            const auto cell = [&](float v) { return std::clamp(int((v + extent) / step), 0, grid - 1); };
            for (int z = cell(std::min({a.z, b.z, c.z})); z <= cell(std::max({a.z, b.z, c.z})); ++z)
                for (int x = cell(std::min({a.x, b.x, c.x})); x <= cell(std::max({a.x, b.x, c.x})); ++x)
                {
                    const float px = (float(x) + 0.5f) * step - extent, pz = (float(z) + 0.5f) * step - extent;
                    const float u = ((px - a.x) * (c.z - a.z) - (c.x - a.x) * (pz - a.z)) / area;
                    const float v = ((b.x - a.x) * (pz - a.z) - (px - a.x) * (b.z - a.z)) / area;
                    if (u >= 0.0f && v >= 0.0f && u + v <= 1.0f)
                        f(size_t(z) * grid + size_t(x), a.y + u * (b.y - a.y) + v * (c.y - a.y));
                }
        }

        void add(const math::vec3& a, const math::vec3& b, const math::vec3& c)
        {
            cells(a, b, c, [&](size_t i, float y) { height[i] = std::max(height[i], y); });
        }

        bool covered(const math::vec3& a, const math::vec3& b, const math::vec3& c) const
        {
            bool hit = false;
            cells(a, b, c, [&](size_t i, float y) { hit = hit || height[i] > y + clearance; });
            return hit;
        }
    };
}

bool graphics::generate_paint_uvs(ModelData& data)
{
    constexpr int grid = 512;
    constexpr float pad = 0.003f;
    std::vector<int> owner(size_t(grid) * grid, -1), local(size_t(grid) * grid, -1);
    size_t covered = 0, shared = 0;
    for (size_t mi = 0; mi < data.meshes.size(); ++mi)
    {
        const MeshData& mesh = data.meshes[mi];
        if (mesh.uvs[1].size() != mesh.positions.size())
            continue;
        std::fill(local.begin(), local.end(), -1);
        size_t own = 0, self = 0;
        raster_uv_triangles(mesh, grid,
                            [&](size_t i, size_t t)
                            {
                                ++own;
                                if (local[i] >= 0 && local[i] != int(t))
                                    ++self;
                                local[i] = int(t);
                                if (owner[i] >= 0 && owner[i] != int(mi))
                                    ++shared;
                                owner[i] = int(mi);
                            });
        covered += own;
        shared += self;
    }
    if (covered == 0 || shared * 50 < covered)
        return false;

    constexpr float cell = 128.0f, slab = 8.0f;
    constexpr float paint_map_extent = 1000.0f;
    constexpr float paint_slope_cos = 0.0175f;
    constexpr int outside = INT32_MAX;
    struct MeshCharts
    {
        std::vector<int> chartOfTri;
    };
    FloorTop floorTop{paint_map_extent};
    for (const MeshData& mesh : data.meshes)
    {
        if (mesh.uvs[1].size() != mesh.positions.size() ||
            !(material_flag(data, mesh, "wall_paintable", false) || material_flag(data, mesh, "floor_paintable", true)))
            continue;
        for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3)
        {
            const math::vec3 a = mesh.positions[mesh.indices[t]], b = mesh.positions[mesh.indices[t + 1]],
                             c = mesh.positions[mesh.indices[t + 2]];
            if (paint_facing(math::cross(b - a, c - a)) == 4)
                floorTop.add(a, b, c);
        }
    }

    std::vector<MeshCharts> charts(data.meshes.size());
    std::vector<PaintRect> rects;
    std::unordered_map<u64, int> rectOf;
    for (size_t mi = 0; mi < data.meshes.size(); ++mi)
    {
        const MeshData& mesh = data.meshes[mi];
        const size_t tris = mesh.indices.size() / 3;
        if (tris == 0 || mesh.uvs[1].size() != mesh.positions.size())
            continue;
        MeshCharts& mc = charts[mi];
        mc.chartOfTri.resize(tris);
        const bool wall = material_flag(data, mesh, "wall_paintable", false);
        const bool floor = wall || material_flag(data, mesh, "floor_paintable", true);
        for (size_t t = 0; t < tris; ++t)
        {
            const math::vec3 a = mesh.positions[mesh.indices[t * 3]], b = mesh.positions[mesh.indices[t * 3 + 1]],
                             c = mesh.positions[mesh.indices[t * 3 + 2]];
            const math::vec3 centre = (a + b + c) * (1.0f / 3.0f);
            if (std::fabs(centre.x) > paint_map_extent || std::fabs(centre.z) > paint_map_extent)
            {
                mc.chartOfTri[t] = outside;
                continue;
            }
            const math::vec3 up = math::cross(b - a, c - a);
            const int facing = paint_facing(up);
            const bool slope = facing < 4 && up.y > paint_slope_cos * math::length(up);
            if (facing == 5 || (facing < 4 && !wall && !(slope && floor)) || (facing == 4 && !floor))
            {
                mc.chartOfTri[t] = outside;
                continue;
            }
            const math::vec2 p = paint_project(centre, facing);
            const bool open = facing == 4 && !floorTop.covered(a, b, c);
            const float depth = facing == 4 ? centre.y : facing < 2 ? centre.x : centre.z;
            const auto q = [](float v, float step) { return u64(u32(i32(std::floor(v / step)) + 0x8000) & 0xFFFFu); };
            const u64 key = open ? u64(5) << 48 : u64(facing) << 48 | q(p.x, cell) << 32 | q(p.y, cell) << 16 | q(depth, slab);
            const auto [it, fresh] = rectOf.try_emplace(key, int(rects.size()));
            if (fresh)
            {
                PaintRect r;
                r.mesh = mi;
                r.facing = facing;
                r.lo = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
                r.hi = {-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};
                rects.push_back(r);
            }
            mc.chartOfTri[t] = it->second;
            PaintRect& r = rects[size_t(it->second)];
            for (const math::vec3& v : {a, b, c})
            {
                const math::vec2 uv = paint_project(v, facing);
                r.lo = {std::min(r.lo.x, uv.x), std::min(r.lo.y, uv.y)};
                r.hi = {std::max(r.hi.x, uv.x), std::max(r.hi.y, uv.y)};
            }
        }
    }
    if (rects.empty())
        return false;
    for (PaintRect& r : rects)
    {
        r.w = std::max(r.hi.x - r.lo.x, 1e-4f);
        r.h = std::max(r.hi.y - r.lo.y, 1e-4f);
    }

    std::vector<size_t> order(rects.size());
    for (size_t i = 0; i < order.size(); ++i)
        order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return rects[a].h > rects[b].h; });
    std::vector<PaintRect> sorted;
    sorted.reserve(rects.size());
    for (size_t i : order)
        sorted.push_back(rects[i]);
    float lo = 0.0f, hi = 0.0f;
    for (const PaintRect& r : sorted)
        hi = std::max(hi, 1.0f / std::max(r.w, r.h));
    for (int i = 0; i < 40; ++i)
    {
        const float mid = (lo + hi) * 0.5f;
        if (shelf_pack(sorted, mid, pad))
            lo = mid;
        else
            hi = mid;
    }
    shelf_pack(sorted, lo, pad);
    for (size_t i = 0; i < order.size(); ++i)
        rects[order[i]].origin = sorted[i].origin;

    for (size_t mi = 0; mi < data.meshes.size(); ++mi)
    {
        MeshData& mesh = data.meshes[mi];
        const MeshCharts& mc = charts[mi];
        if (mc.chartOfTri.empty())
            continue;
        const size_t n = mesh.positions.size();
        std::vector<int> chartOfVert(n, -1);
        std::unordered_map<u64, u32> copies;
        const auto copy_vertex = [&](u32 v)
        {
            const auto dup = [&](auto& attr)
            {
                if (attr.size() == n || attr.size() > n)
                    attr.push_back(attr[v]);
            };
            dup(mesh.positions);
            dup(mesh.normals);
            dup(mesh.tangents);
            for (auto& uv : mesh.uvs)
                dup(uv);
            dup(mesh.colors);
            dup(mesh.joints);
            dup(mesh.weights);
            return u32(mesh.positions.size() - 1);
        };
        std::vector<int> chartOfOut;
        for (size_t t = 0; t < mc.chartOfTri.size(); ++t)
        {
            const int chart = mc.chartOfTri[t];
            for (int k = 0; k < 3; ++k)
            {
                u32& v = mesh.indices[t * 3 + k];
                if (chartOfVert[v] < 0 || chartOfVert[v] == chart)
                {
                    chartOfVert[v] = chart;
                    continue;
                }
                const u64 key = u64(v) << 32 | u32(chart);
                auto it = copies.find(key);
                if (it == copies.end())
                {
                    it = copies.emplace(key, copy_vertex(v)).first;
                    chartOfVert.push_back(chart);
                }
                v = it->second;
            }
        }
        auto& out = mesh.uvs[paint_uv_set];
        out.assign(mesh.positions.size(), math::vec2{0.0f, 0.0f});
        for (size_t v = 0; v < out.size(); ++v)
            if (chartOfVert[v] == outside)
                out[v] = {-1.0f, -1.0f};
            else if (chartOfVert[v] >= 0)
            {
                const PaintRect& r = rects[size_t(chartOfVert[v])];
                out[v] = r.origin + (paint_project(mesh.positions[v], r.facing) - r.lo) * lo;
            }
    }
    LOG(Debug) << "paint uvs: " << rects.size() << " charts, " << lo << " uv per unit";
    return true;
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
