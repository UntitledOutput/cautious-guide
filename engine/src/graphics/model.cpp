#include "graphics/model.hpp"

#include "io/filesystem.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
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
            default:
                throw std::runtime_error("compressed textures aren't supported yet");
        }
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

ModelHandle ModelCache::load(const std::string& path)
{
    const std::string key = std::filesystem::path(path).lexically_normal().generic_string();
    if (auto it = byPath.find(key); it != byPath.end())
        return it->second;

    if (!resolver)
        throw std::runtime_error("set a material resolver before loading models");

    assets.push_back(upload(read(key)));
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

    assets.push_back(upload(read(data, ext)));
    const ModelHandle h = ModelHandle(assets.size() - 1);
    byPath.emplace(key, h);
    settings = {};
    return h;
}

ModelHandle ModelCache::generate(std::string key, const ModelData& data)
{
    if (!resolver)
        throw std::runtime_error("set a material resolver before loading models");

    if (auto it = byPath.find(key); it != byPath.end())
        return it->second;

    assets.push_back(upload(data));
    const ModelHandle h = ModelHandle(assets.size() - 1);
    byPath.emplace(key, h);
    settings = {};
    return h;
}

const ModelHandle ModelCache::find(std::string path)
{
    if (auto it = byPath.find(path); it != byPath.end())
        return it->second;

    throw std::runtime_error("no model with key " + path);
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

ModelAsset ModelCache::upload(const ModelData& data)
{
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

        const TextureHandle h =
            renderer.create_texture({int(t.width), int(t.height), t.mips[0], pixel_format(t.format), t.srgb});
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
    asset.animations = data.animations;
    asset.materialData = data.materials;
    asset.materialAnims = data.materialAnims;
    asset.visibilityAnims = data.visibilityAnims;
    asset.skins = data.skins;
    asset.restWorld.resize(asset.nodes.size());
    compute_node_world(asset.nodes, asset.restWorld);

    if (settings.keepCollisionGeometry)
        asset.collision = build_collision_geometry(data, asset.restWorld);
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
                        texel(size_t(y) * size_t(grid) + size_t(x));
                }
        }
    }

    float triangle_area(math::vec3 a, math::vec3 b, math::vec3 c) { return 0.5f * math::length(math::cross(b - a, c - a)); }

    float uv_area(math::vec2 a, math::vec2 b, math::vec2 c)
    {
        return 0.5f * std::fabs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));
    }

    struct PaintRect
    {
        size_t mesh = 0;
        math::vec2 lo{}, hi{};
        float density = 1.0f;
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

bool graphics::generate_paint_uvs(ModelData& data)
{
    constexpr int grid = 256;
    constexpr float pad = 0.004f;
    std::vector<int> owner(size_t(grid) * grid, -1);
    size_t covered = 0, shared = 0;
    for (size_t mi = 0; mi < data.meshes.size(); ++mi)
    {
        const MeshData& mesh = data.meshes[mi];
        if (mesh.uvs[1].size() != mesh.positions.size())
            continue;
        raster_uv_triangles(mesh, grid,
                            [&](size_t i)
                            {
                                ++covered;
                                if (owner[i] >= 0 && owner[i] != int(mi))
                                    ++shared;
                                else
                                    owner[i] = int(mi);
                            });
    }
    if (covered == 0 || shared * 50 < covered)
        return false;

    std::vector<PaintRect> rects;
    for (size_t mi = 0; mi < data.meshes.size(); ++mi)
    {
        const MeshData& mesh = data.meshes[mi];
        const auto& uv = mesh.uvs[1];
        if (uv.size() != mesh.positions.size() || uv.empty())
            continue;
        PaintRect r;
        r.mesh = mi;
        r.lo = uv[0];
        r.hi = uv[0];
        for (const math::vec2& p : uv)
        {
            r.lo = {std::min(r.lo.x, p.x), std::min(r.lo.y, p.y)};
            r.hi = {std::max(r.hi.x, p.x), std::max(r.hi.y, p.y)};
        }
        float world = 0.0f, flat = 0.0f;
        for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3)
        {
            const u32 a = mesh.indices[t], b = mesh.indices[t + 1], c = mesh.indices[t + 2];
            world += triangle_area(mesh.positions[a], mesh.positions[b], mesh.positions[c]);
            flat += uv_area(uv[a], uv[b], uv[c]);
        }
        r.density = flat > 1e-12f ? std::sqrt(world / flat) : 1.0f;
        r.w = std::max(r.hi.x - r.lo.x, 1e-4f) * r.density;
        r.h = std::max(r.hi.y - r.lo.y, 1e-4f) * r.density;
        rects.push_back(r);
    }
    if (rects.empty())
        return false;

    std::sort(rects.begin(), rects.end(), [](const PaintRect& a, const PaintRect& b) { return a.h > b.h; });
    float lo = 0.0f, hi = 0.0f;
    for (const PaintRect& r : rects)
        hi = std::max(hi, 1.0f / std::max(r.w, r.h));
    for (int i = 0; i < 40; ++i)
    {
        const float mid = (lo + hi) * 0.5f;
        if (shelf_pack(rects, mid, pad))
            lo = mid;
        else
            hi = mid;
    }
    shelf_pack(rects, lo, pad);

    for (const PaintRect& r : rects)
    {
        MeshData& mesh = data.meshes[r.mesh];
        const float k = r.density * lo;
        auto& out = mesh.uvs[paint_uv_set];
        out.resize(mesh.uvs[1].size());
        for (size_t i = 0; i < out.size(); ++i)
            out[i] = r.origin + (mesh.uvs[1][i] - r.lo) * k;
    }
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

        DrawCall dc{};
        dc.mesh = part.mesh;
        dc.material = mat;
        dc.castShadow = castShadow;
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
