#include "fx/paint.hpp"

#include "core/profiler.hpp"
#include "graphics/model_data.hpp"
#include "scene/transform.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fx
{
    namespace
    {
        math::vec3 vec_min(math::vec3 a, math::vec3 b)
        {
            return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)};
        }

        math::vec3 vec_max(math::vec3 a, math::vec3 b)
        {
            return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)};
        }

        constexpr size_t coverage_counters = 3;
        constexpr float gain_area_scale = 1024.0f;
        constexpr float circle_area_scale = 1048576.0f;
        constexpr float circle_filled = 0.85f;
        constexpr int tile_texels = 32;
        constexpr float tile_margin = 4.0f;
        constexpr float block_margin = 1.0f;
        constexpr u32 most_blocks = 65535;
        constexpr size_t tree_branches = 8;

        void cover_tiles(std::vector<PaintTile>& tiles, int size, std::span<const math::vec3> positions,
                         std::span<const math::vec2> uvs, std::span<const u32> indices)
        {
            const int across = (size + tile_texels - 1) / tile_texels;
            for (size_t t = 0; t + 2 < indices.size(); t += 3)
            {
                const u32 ia = indices[t], ib = indices[t + 1], ic = indices[t + 2];
                const math::vec2 a = uvs[ia], b = uvs[ib], c = uvs[ic];
                const auto first = [&](float v)
                { return std::clamp(int(std::floor((v * float(size) - tile_margin) / tile_texels)), 0, across - 1); };
                const auto last = [&](float v)
                { return std::clamp(int(std::floor((v * float(size) + tile_margin) / tile_texels)), 0, across - 1); };
                if (std::max({a.x, b.x, c.x}) < 0.0f || std::max({a.y, b.y, c.y}) < 0.0f)
                    continue;
                const math::vec3 pa = positions[ia], pb = positions[ib], pc = positions[ic];
                const math::vec3 lo = vec_min(pa, vec_min(pb, pc)), hi = vec_max(pa, vec_max(pb, pc));
                for (int y = first(std::min({a.y, b.y, c.y})); y <= last(std::max({a.y, b.y, c.y})); ++y)
                    for (int x = first(std::min({a.x, b.x, c.x})); x <= last(std::max({a.x, b.x, c.x})); ++x)
                    {
                        PaintTile& tile = tiles[size_t(y) * size_t(across) + size_t(x)];
                        const bool empty = tile.min.x > tile.max.x;
                        tile.min = empty ? lo : vec_min(tile.min, lo);
                        tile.max = empty ? hi : vec_max(tile.max, hi);
                    }
            }
        }

        std::shared_ptr<const std::vector<PaintTile>> build_tiles(const graphics::CollisionGeometry& geo, int size,
                                                                  std::span<const PaintPatch> patches)
        {
            const size_t across = size_t((size + tile_texels - 1) / tile_texels);
            auto tiles = std::make_shared<std::vector<PaintTile>>(across * across);
            cover_tiles(*tiles, size, geo.positions, geo.uv1, geo.indices);

            // the rims stick out past the model
            for (const PaintPatch& patch : patches)
            {
                if (!patch.mesh)
                    continue;

                const auto& uvs = graphics::paint_uvs(*patch.mesh);
                if (uvs.size() == patch.mesh->positions.size())
                    cover_tiles(*tiles, size, patch.mesh->positions, uvs, patch.mesh->indices);
            }
            return tiles;
        }

        u32 spread_bits(u32 v)
        {
            v = (v | v << 16) & 0x030000ffu;
            v = (v | v << 8) & 0x0300f00fu;
            v = (v | v << 4) & 0x030c30c3u;
            return (v | v << 2) & 0x09249249u;
        }

        bool overlaps(const PaintTile& a, const PaintTile& b)
        {
            return a.min.x <= b.max.x && a.max.x >= b.min.x && a.min.y <= b.max.y && a.max.y >= b.min.y &&
                   a.min.z <= b.max.z && a.max.z >= b.min.z;
        }

        void grow(PaintTile& into, const PaintTile& by)
        {
            const bool empty = into.min.x > into.max.x;
            into.min = empty ? by.min : vec_min(into.min, by.min);
            into.max = empty ? by.max : vec_max(into.max, by.max);
        }

        bool within(const PaintTile& tile, math::vec3 p, float reach)
        {
            const math::vec3 d = p - vec_max(tile.min, vec_min(tile.max, p));
            return math::dot(d, d) <= reach * reach;
        }

        float splat_reach(const Splat& s)
        {
            const float half = s.positionSize.w;
            if (s.stamp.w < 0.0f)
                return std::max(half * s.normalFalloff.w, half + 0.0001f);
            const float side = std::max(half, math::length(math::vec3{s.stamp.x, s.stamp.y, s.stamp.z})) * 1.4143f;
            return std::hypot(side, s.colorStrength.w);
        }

        bool touches(const PaintTile& tile, const Splat& s)
        {
            return within(tile, {s.positionSize.x, s.positionSize.y, s.positionSize.z}, splat_reach(s));
        }

        struct Corner
        {
            math::vec2 at;
            math::vec3 position;
        };

        struct Outline
        {
            std::array<Corner, 8> corners;
            size_t count = 0;

            void add(const Corner& c) { corners[count++] = c; }
        };

        Outline clipped(const std::array<Corner, 3>& triangle, math::vec2 min, math::vec2 max)
        {
            Outline out;
            for (const Corner& c : triangle)
                out.add(c);
            const std::array<std::array<float, 3>, 4> edges{
                {{1.0f, 0.0f, -min.x}, {-1.0f, 0.0f, max.x}, {0.0f, 1.0f, -min.y}, {0.0f, -1.0f, max.y}}};
            for (const auto& [x, y, d] : edges)
            {
                const Outline in = out;
                out.count = 0;
                for (size_t i = 0; i < in.count; ++i)
                {
                    const Corner &from = in.corners[i], &to = in.corners[(i + 1) % in.count];
                    const float inside = from.at.x * x + from.at.y * y + d, next = to.at.x * x + to.at.y * y + d;
                    if (inside >= 0.0f)
                        out.add(from);
                    if ((inside >= 0.0f) != (next >= 0.0f))
                    {
                        const float t = inside / (inside - next);
                        out.add({from.at + (to.at - from.at) * t, from.position + (to.position - from.position) * t});
                    }
                }
            }
            return out;
        }

        template <typename T>
        std::span<const byte> bytes_of(const std::vector<T>& values)
        {
            return {reinterpret_cast<const byte*>(values.data()), values.size() * sizeof(T)};
        }
    }

    std::vector<PaintBlock> paint_blocks(const graphics::CollisionGeometry& geo, int size)
    {
        const int across = (size + paint_block_texels - 1) / paint_block_texels;
        std::vector<std::vector<PaintTile>> parts(size_t(across) * size_t(across));
        for (size_t t = 0; t + 2 < geo.indices.size(); t += 3)
        {
            const u32 ia = geo.indices[t], ib = geo.indices[t + 1], ic = geo.indices[t + 2];
            const math::vec2 a = geo.uv1[ia] * float(size), b = geo.uv1[ib] * float(size),
                             c = geo.uv1[ic] * float(size);
            if (std::max({a.x, b.x, c.x}) < 0.0f || std::max({a.y, b.y, c.y}) < 0.0f)
                continue;
            const auto block = [&](float v)
            { return std::clamp(int(std::floor(v / float(paint_block_texels))), 0, across - 1); };
            const math::vec3 pa = geo.positions[ia], pb = geo.positions[ib], pc = geo.positions[ic];
            const int lastX = block(std::max({a.x, b.x, c.x}) + block_margin);
            const int lastY = block(std::max({a.y, b.y, c.y}) + block_margin);
            for (int y = block(std::min({a.y, b.y, c.y}) - block_margin); y <= lastY; ++y)
                for (int x = block(std::min({a.x, b.x, c.x}) - block_margin); x <= lastX; ++x)
                {
                    const math::vec2 first{float(x * paint_block_texels) - block_margin,
                                           float(y * paint_block_texels) - block_margin};
                    const float side = float(paint_block_texels) + 2.0f * block_margin;
                    const Outline part =
                        clipped({{{a, pa}, {b, pb}, {c, pc}}}, first, {first.x + side, first.y + side});
                    if (part.count == 0)
                        continue;
                    math::vec3 low = part.corners[0].position, high = low;
                    for (size_t i = 1; i < part.count; ++i)
                    {
                        low = vec_min(low, part.corners[i].position);
                        high = vec_max(high, part.corners[i].position);
                    }
                    const math::vec3 slack{0.01f, 0.01f, 0.01f};
                    low = low - slack;
                    high = high + slack;
                    const PaintTile bounds{low, high};
                    std::vector<PaintTile>& there = parts[size_t(y) * size_t(across) + size_t(x)];
                    const auto near = std::find_if(there.begin(), there.end(),
                                                   [&](const PaintTile& p) { return overlaps(p, bounds); });
                    if (near == there.end())
                        there.push_back(bounds);
                    else
                        grow(*near, bounds);
                }
        }
        std::vector<PaintBlock> blocks;
        for (u32 i = 0; i < u32(parts.size()); ++i)
            for (const PaintTile& part : parts[i])
                blocks.push_back({i % u32(across) | i / u32(across) << 16, part});
        return blocks;
    }

    PaintBlockTree::PaintBlockTree(std::span<const PaintBlock> blocks)
    {
        PaintTile all;
        std::vector<std::pair<u32, u32>> order;
        for (u32 i = 0; i < u32(blocks.size()); ++i)
        {
            order.emplace_back(0u, i);
            grow(all, blocks[i].bounds);
        }
        if (order.empty())
            return;

        const math::vec3 span = all.max - all.min;
        for (auto& [key, i] : order)
        {
            const math::vec3 at = (blocks[i].bounds.min + blocks[i].bounds.max) * 0.5f - all.min;
            const auto part = [](float v, float whole)
            { return spread_bits(u32(std::clamp(v / std::max(whole, 1e-6f), 0.0f, 1.0f) * 1023.0f)); };
            key = part(at.x, span.x) | part(at.y, span.y) << 1 | part(at.z, span.z) << 2;
        }
        std::sort(order.begin(), order.end());

        levels.emplace_back();
        places.reserve(order.size());
        levels.back().reserve(order.size());
        for (const auto& [key, i] : order)
        {
            places.push_back(blocks[i].place);
            levels.back().push_back(blocks[i].bounds);
        }
        while (levels.back().size() > 1)
        {
            const std::vector<PaintTile>& below = levels.back();
            std::vector<PaintTile> above((below.size() + tree_branches - 1) / tree_branches);
            for (size_t i = 0; i < below.size(); ++i)
                grow(above[i / tree_branches], below[i]);
            levels.push_back(std::move(above));
        }
    }

    void PaintBlockTree::find(math::vec3 center, math::vec3 half, std::vector<u32>& found) const
    {
        if (levels.empty())
            return;
        const auto first = std::ptrdiff_t(found.size());
        visit(levels.size() - 1, 0, center, half, found);
        std::sort(found.begin() + first, found.end());
        found.erase(std::unique(found.begin() + first, found.end()), found.end());
    }

    void PaintBlockTree::visit(size_t level, size_t index, math::vec3 center, math::vec3 half,
                               std::vector<u32>& found) const
    {
        if (!overlaps(levels[level][index], {center - half, center + half}))
            return;
        if (level == 0)
        {
            found.push_back(places[index]);
            return;
        }
        const size_t first = index * tree_branches;
        const size_t end = std::min(first + tree_branches, levels[level - 1].size());
        for (size_t i = first; i < end; ++i)
            visit(level - 1, i, center, half, found);
    }

    PaintShares paint_shares(float first, float second, float all, float whole)
    {
        if (all <= 0.0f)
            return {};
        const float total = std::max(all, whole);
        return {{first / total, second / total}, true};
    }

    std::array<float, 3> join_areas(std::array<float, 3> middle, std::array<float, 3> beside, float circle)
    {
        const float missing = std::max(circle - middle[2], 0.0f);
        const float used = beside[2] > missing ? missing / beside[2] : 1.0f;
        for (size_t i = 0; i < middle.size(); ++i)
            middle[i] += beside[i] * used;
        return middle;
    }

    PaintMgr::PaintMgr(graphics::RenderMgr& _renderer, const PaintShaders& _shaders)
        : renderer(_renderer)
        , shaders(_shaders)
    {
        for (size_t rim = 0; rim < bakeMaterials.size(); ++rim)
            for (size_t i = 0; i < bakeMaterials[rim].size(); ++i)
            {
                graphics::MaterialHandle& material = bakeMaterials[rim][i];
                material = renderer.create_material(shaders.bake);
                renderer.set_material_param(material, "surface", float(i));
                renderer.set_material_param(material, "inside", rim ? 0.5f : 1.0f);
                renderer.set_material_render_params(material,
                                                    {.blend = false, .depthWrite = false, .cullBack = false});
            }
        set_stamps({});
    }

    PaintableObject PaintMgr::create_paintable(const graphics::ModelAsset& model, int textureSize,
                                               const std::function<PaintFaces(u32 materialSlot)>& faces,
                                               std::span<const PaintPatch> patches)
    {
        const int size = textureSize > 0 ? textureSize : globalPaintTextureSize;
        PaintableObject p;
        p.size = size;

        p.bakeTarget = renderer.create_render_target(
            {.width = size,
             .height = size,
             .colorFormats = {graphics::PixelFormat::RGBA32F, graphics::PixelFormat::RGBA16F},
             .shaderImages = true});

        p.geometry = model.collision;
        const bool skinned = std::any_of(model.parts.begin(), model.parts.end(), [](const auto& part) { return part.skin >= 0; });
        if (p.geometry && !skinned && p.geometry->uv1.size() == p.geometry->positions.size())
        {
            p.tiles = build_tiles(*p.geometry, size, patches);
            if (shaders.area != graphics::invalid_handle)
                p.blocks = std::make_shared<const PaintBlockTree>(paint_blocks(*p.geometry, size));
        }

        const std::vector<byte> blank(size_t(size) * size * 4, 0);
        p.paintTexture =
            renderer.create_texture({size, size, blank, graphics::PixelFormat::R32Uint, false, false, true, true});
        p.displayTexture =
            renderer.create_texture({size, size, blank, graphics::PixelFormat::RG8, false, false, true, true});
        p.nearestTexture =
            renderer.create_texture({size, size, blank, graphics::PixelFormat::R32Uint, false, false, true, true});

        for (const auto& part : model.parts)
        {
            const PaintFaces kind = faces ? faces(part.materialSlot) : PaintFaces::ByAngle;
            graphics::DrawCall dc{
                .mesh = part.mesh, .material = bakeMaterials[0][size_t(kind)], .target = p.bakeTarget};
            if (part.skin >= 0 && size_t(part.skin) < model.skins.size())
            {
                const graphics::SkinData& skin = model.skins[size_t(part.skin)];
                std::vector<math::mat4> joints(skin.joints.size());
                for (size_t i = 0; i < joints.size(); ++i)
                    joints[i] = model.restWorld[skin.joints[i]] * skin.inverseBind[i];
                dc.jointOffset = renderer.push_joints(joints);
                dc.jointCount = u32(joints.size());
                dc.model = math::mat4::identity();
            }
            else
                dc.model = model.restWorld[part.node];
            renderer.submit_draw_call(dc);
        }

        for (const PaintPatch& patch : patches)
        {
            if (!patch.mesh || patch.mesh->indices.empty())
                continue;
            p.patches.push_back(graphics::create_mesh(renderer, *patch.mesh));
            renderer.submit_draw_call({.mesh = p.patches.back(),
                                       .material = bakeMaterials[patch.rim][size_t(patch.faces)],
                                       .model = math::mat4::identity(),
                                       .order = patch.rim ? -1 : 1,
                                       .target = p.bakeTarget});
        }

        return p;
    }

    void release_paintable(graphics::RenderMgr& renderer, PaintableObject& p)
    {
        renderer.destroy_render_target(p.bakeTarget);
        renderer.destroy_texture(p.paintTexture);
        renderer.destroy_texture(p.displayTexture);
        renderer.destroy_texture(p.nearestTexture);
        for (graphics::MeshHandle patch : p.patches)
            renderer.destroy_mesh(patch);
        p.patches.clear();
        p.bakeTarget = graphics::invalid_handle;
        p.paintTexture = graphics::invalid_handle;
        p.displayTexture = graphics::invalid_handle;
        p.nearestTexture = graphics::invalid_handle;
        p.nearestReady = false;
        p.pending.clear();
        p.pendingLocal.clear();
        p.presses.clear();
        p.geometry.reset();
        p.tiles.reset();
    }

    bool PaintMgr::request_coverage(std::span<const CoverageTarget> targets)
    {
        coveragePending = false;
        if (targets.empty() || shaders.count == graphics::invalid_handle)
            return false;

        const std::array<u32, coverage_counters> zero{};
        const std::span<const byte> bytes{reinterpret_cast<const byte*>(zero.data()), sizeof(zero)};
        if (coverageBuffer == graphics::invalid_handle)
            coverageBuffer = renderer.create_buffer(
                {sizeof(zero), graphics::BufferUsage::Storage | graphics::BufferUsage::Readback, bytes});
        else
            renderer.update_buffer(coverageBuffer, 0, bytes);

        for (const CoverageTarget& target : targets)
        {
            const PaintableObject& p = *target.paintable;
            if (p.bakeTarget == graphics::invalid_handle || p.paintTexture == graphics::invalid_handle)
                continue;
            const u32 side = u32(p.size > 0 ? p.size : globalPaintTextureSize);
            auto d = renderer.make_dispatch(shaders.count);
            d.groups = renderer.groups_for(shaders.count, side, side);
            renderer.set_dispatch_buffer(d, "Coverage", coverageBuffer, graphics::Access::ReadWrite);
            renderer.set_dispatch_image(d, "paintTex", p.paintTexture, graphics::Access::Read);
            renderer.set_dispatch_image(d, "positionTex", renderer.render_target_texture(p.bakeTarget, 0),
                                        graphics::Access::Read);
            renderer.set_dispatch_image(d, "normalTex", renderer.render_target_texture(p.bakeTarget, 1),
                                        graphics::Access::Read);
            renderer.set_dispatch_param(d, "minY", paintMinY);
            renderer.set_dispatch_param(d, "maxY", paintMaxY);
            renderer.set_dispatch_param(d, "floorCos", countFloorCos);
            renderer.set_dispatch_param(d, "fromAbove", u32(countFromAbove));
            renderer.set_dispatch_param(d, "areaScale", coverage_area_scale);
            renderer.set_dispatch_param(d, "threshold", coverageThreshold);
            renderer.set_dispatch_param(d, "model", target.model);
            renderer.submit_dispatch(std::move(d));
        }
        coverageSerial = renderer.frame_serial();
        coveragePending = true;
        return true;
    }

    std::optional<PaintCoverage> PaintMgr::take_coverage()
    {
        if (!coveragePending || !renderer.frame_complete(coverageSerial))
            return std::nullopt;
        coveragePending = false;
        read_gains();
        std::array<u32, coverage_counters> counts{};
        renderer.read_buffer(coverageBuffer, 0, {reinterpret_cast<byte*>(counts.data()), sizeof(counts)});
        PaintCoverage out;
        for (size_t i = 0; i < out.teams.size(); ++i)
            out.teams[i] = counts[i];
        out.paintable = counts[out.teams.size()];
        return out;
    }

    void PaintMgr::set_stamps(std::span<const graphics::TextureData> stamps)
    {
        const int cell = stampCellSize;
        const int rows = std::max(1, int((stamps.size() + stampColumns - 1) / stampColumns));
        const int w = cell * stampColumns;
        const int h = cell * rows;
        std::vector<byte> atlas(size_t(w) * h * 4, 0);

        stampNames.clear();
        for (size_t i = 0; i < stamps.size(); ++i)
        {
            const auto& t = stamps[i];
            stampNames[t.name] = int(i);
            if (t.mips.empty())
                continue;

            const auto& src = t.mips[0];
            const int ox = int(i % stampColumns) * cell;
            const int oy = int(i / stampColumns) * cell;
            for (int y = 0; y < cell; ++y)
                for (int x = 0; x < cell; ++x)
                {
                    const int sx = std::min(int((x + 0.5f) * t.width / cell), int(t.width) - 1);
                    const int sy = std::min(int((y + 0.5f) * t.height / cell), int(t.height) - 1);
                    std::memcpy(&atlas[(size_t(oy + y) * w + ox + x) * 4], &src[(size_t(sy) * t.width + sx) * 4], 4);
                }
        }

        stampAtlas = renderer.create_texture({w, h, atlas, graphics::PixelFormat::RGBA8, false, false, true, true});
    }

    int PaintMgr::stamp_index(std::string_view name) const
    {
        const auto it = stampNames.find(std::string(name));
        return it != stampNames.end() ? it->second : -1;
    }

    bool PaintMgr::takes_mark(const PaintMark& mark) const
    {
        return mark.color >= 0 && mark.color <= 1 && mark.position.y >= paintMinY && mark.position.y <= paintMaxY;
    }

    Splat PaintMgr::make_splat(const PaintMark& mark, float strength, float tally) const
    {
        const math::vec3 p = mark.position, n = mark.normal;
        const float depth = mark.depth <= 0.0f && layerHeight > 0.0f ? layerHeight * 0.5f : mark.depth;
        math::vec4 stampData{0, 0, 0, -1};
        if (mark.stamp >= 0 && size_t(mark.stamp) < stampNames.size())
        {
            const float len = math::length(mark.heading);
            const float reach = mark.halfLength > 0.0f ? mark.halfLength : mark.halfWidth;
            const math::vec3 dir = len > 1e-5f ? mark.heading * (reach / len) : math::vec3{};
            stampData = {dir.x, dir.y, dir.z, float(mark.stamp)};
        }

        return {
            {p.x, p.y, p.z, mark.halfWidth},
            {n.x, n.y, n.z, paintFalloff},
            {float(mark.color), strength, tally, depth},
            stampData,
        };
    }

    void PaintMgr::apply_paint(PaintableObject& paintable, const PaintMark& mark)
    {
        if (!acceptPaint || !takes_mark(mark))
            return;
        paintable.pending.push_back(
            make_splat(mark, float(std::max(mark.coats, 1)), paintable.tallied ? float(std::max(mark.tally, -1) + 1) : 0.0f));
    }

    void PaintMgr::press_paint(PaintableObject& paintable, const PaintMark& mark)
    {
        if (!takes_mark(mark))
            return;
        const Splat press = make_splat(mark, -1.0f, 0.0f);
        if (press.stamp.w >= 0.0f)
            paintable.presses.push_back(press);
    }

    void PaintMgr::clear_paint(PaintableObject& paintable)
    {
        paintable.pending.clear();
        paintable.pendingLocal.clear();
        paintable.presses.clear();
        paintable.clearing = true;
    }

    void PaintMgr::flush(ecs::World& world, const physics::PhysicsWorld& physics)
    {
        {
            prof::Scope scope("ink_read");
            read_probe_results(world);
            read_areas(world);
            read_gains();
        }
        {
            prof::Scope scope("ink_marks");
            flush_splats(world);
        }
        prof::Scope scope("ink_probes");
        queue_probes(world, physics);
    }

    void PaintMgr::ensure_buffer(graphics::BufferHandle& buffer, size_t bytes, graphics::BufferUsage usage)
    {
        if (buffer == graphics::invalid_handle)
            buffer = renderer.create_buffer({std::max<size_t>(bytes, 256), usage, {}});
        else if (renderer.buffer_size(buffer) < bytes)
            renderer.resize_buffer(buffer, bytes * 2);
    }

    void PaintMgr::upload(graphics::BufferHandle& buffer, std::span<const byte> bytes, graphics::BufferUsage usage)
    {
        ensure_buffer(buffer, bytes.size(), usage);
        renderer.update_buffer(buffer, 0, bytes);
    }

    PaintMgr::GainSlot& PaintMgr::free_gain_slot(u32 count)
    {
        auto slot = std::find_if(gainSlots.begin(), gainSlots.end(), [](const GainSlot& s) { return s.count == 0; });
        if (slot == gainSlots.end())
            slot = gainSlots.insert(gainSlots.end(), GainSlot{});
        upload(slot->buffer, bytes_of(std::vector<u32>(count, 0)),
               graphics::BufferUsage::Storage | graphics::BufferUsage::Readback);
        slot->count = count;
        slot->serial = renderer.frame_serial();
        return *slot;
    }

    void PaintMgr::read_gains()
    {
        for (GainSlot& slot : gainSlots)
        {
            if (slot.count == 0 || !renderer.frame_complete(slot.serial))
                continue;
            std::vector<u32> areas(slot.count);
            renderer.read_buffer(slot.buffer, 0,
                                 {reinterpret_cast<byte*>(areas.data()), areas.size() * sizeof(u32)});
            slot.count = 0;
            for (size_t i = 0; i < areas.size(); ++i)
                if (areas[i] > 0 && onGain)
                    onGain(int(i), float(areas[i]) / gain_area_scale);
        }
    }

    void PaintMgr::forget_gains()
    {
        for (GainSlot& slot : gainSlots)
        {
            if (slot.buffer != graphics::invalid_handle)
                renderer.destroy_buffer(slot.buffer);
            slot = {};
        }
        gainSlots.clear();
    }

    void PaintMgr::read_areas(ecs::World& world)
    {
        for (size_t k = 0; k < areaSlots.size(); ++k)
        {
            AreaSlot& slot = areaSlots[(nextAreaSlot + k) % areaSlots.size()];
            if (slot.owners.empty() || !renderer.frame_complete(slot.serial))
                continue;
            std::vector<std::array<u32, 3>> areas(slot.owners.size());
            renderer.read_buffer(slot.areaBuffer, 0,
                                 {reinterpret_cast<byte*>(areas.data()), areas.size() * sizeof(areas[0])});
            constexpr float circle = std::numbers::pi_v<float> * circle_area_scale;
            for (size_t i = 0; i < areas.size(); ++i)
            {
                const AreaOwner& owner = slot.owners[i];
                PaintProbe* probe = owner.beside ? nullptr : world.try_get<PaintProbe>(owner.entity);
                if (!probe)
                    continue;
                std::array<float, 3> beside{};
                for (size_t other = 0; other < areas.size(); ++other)
                    if (slot.owners[other].beside && slot.owners[other].entity == owner.entity)
                        for (size_t part = 0; part < beside.size(); ++part)
                            beside[part] += float(areas[other][part]);
                const auto [first, second, all] =
                    join_areas({float(areas[i][0]), float(areas[i][1]), float(areas[i][2])}, beside, circle);
                probe->around = paint_shares(first, second, all, circle * circle_filled);
            }
            slot.owners.clear();
        }
    }

    void PaintMgr::queue_areas(std::vector<AreaQuery>& queries)
    {
        AreaSlot& slot = areaSlots[nextAreaSlot];
        if (queries.empty() || shaders.area == graphics::invalid_handle || !slot.owners.empty())
            return;
        nextAreaSlot = (nextAreaSlot + 1) % u32(areaSlots.size());

        std::sort(queries.begin(), queries.end(),
                  [](const AreaQuery& l, const AreaQuery& r) { return l.paintable < r.paintable; });
        std::vector<Circle> circles;
        std::vector<std::array<u32, 2>> jobs;
        std::vector<u32> firstJob;
        std::vector<u32> found;
        for (const AreaQuery& q : queries)
        {
            const PaintableObject& p = *q.paintable;
            const u32 blocksAcross = u32((p.size + paint_block_texels - 1) / paint_block_texels);
            const math::vec4 c = q.circle.centerRadius;
            firstJob.push_back(u32(jobs.size()));
            found.clear();
            if (p.blocks)
            {
                const math::vec4 n = q.circle.normalHeight;
                const auto half = [&](float along)
                { return std::abs(along) * n.w + std::sqrt(std::max(1.0f - along * along, 0.0f)) * c.w; };
                p.blocks->find({c.x, c.y, c.z}, {half(n.x), half(n.y), half(n.z)}, found);
            }
            else
                for (u32 y = 0; y < blocksAcross; ++y)
                    for (u32 x = 0; x < blocksAcross; ++x)
                        found.push_back(x | y << 16);
            for (u32 place : found)
                jobs.push_back({place, u32(circles.size())});
            circles.push_back(q.circle);
            slot.owners.push_back({q.owner, q.beside});
        }
        firstJob.push_back(u32(jobs.size()));
        slot.serial = renderer.frame_serial();
        upload(slot.areaBuffer, bytes_of(std::vector<u32>(queries.size() * 3, 0)),
               graphics::BufferUsage::Storage | graphics::BufferUsage::Readback);
        if (jobs.empty())
            return;
        upload(slot.circleBuffer, bytes_of(circles));
        upload(slot.jobBuffer, bytes_of(jobs));

        for (size_t i = 0; i < queries.size();)
        {
            size_t j = i;
            while (j < queries.size() && queries[j].paintable == queries[i].paintable)
                ++j;
            const PaintableObject& p = *queries[i].paintable;
            const u32 count = firstJob[j] - firstJob[i];
            if (count > 0)
            {
                auto d = renderer.make_dispatch(shaders.area);
                d.groups = renderer.groups_for(shaders.area, std::min(count, most_blocks) * u32(paint_block_texels),
                                               u32(paint_block_texels));
                renderer.set_dispatch_buffer(d, "Circles", slot.circleBuffer, graphics::Access::Read);
                renderer.set_dispatch_buffer(d, "Jobs", slot.jobBuffer, graphics::Access::Read);
                renderer.set_dispatch_buffer(d, "Areas", slot.areaBuffer, graphics::Access::ReadWrite);
                renderer.set_dispatch_image(d, "paintTex", p.paintTexture, graphics::Access::Read);
                renderer.set_dispatch_image(d, "positionTex", renderer.render_target_texture(p.bakeTarget, 0),
                                            graphics::Access::Read);
                renderer.set_dispatch_image(d, "normalTex", renderer.render_target_texture(p.bakeTarget, 1),
                                            graphics::Access::Read);
                renderer.set_dispatch_param(d, "jobOffset", firstJob[i]);
                renderer.set_dispatch_param(d, "areaScale", circle_area_scale);
                renderer.set_dispatch_param(d, "threshold", coverageThreshold);
                renderer.submit_dispatch(std::move(d));
            }
            i = j;
        }
    }

    void PaintMgr::consume_probe_slot(ecs::World& world, ProbeSlot& slot)
    {
        std::vector<math::vec2> results(slot.count);
        renderer.read_buffer(slot.resultBuffer, 0,
                             {reinterpret_cast<byte*>(results.data()), results.size() * sizeof(math::vec2)});

        for (u32 i = 0; i < slot.count; ++i)
        {
            PaintProbe* probe = world.try_get<PaintProbe>(slot.owners[i]);
            if (!probe)
                continue;
            probe->result.coverage = results[i].x;
            probe->result.team = results[i].x >= coverageThreshold ? int(results[i].y + 0.5f) : -1;
        }
        slot.count = 0;
    }

    void PaintMgr::read_probe_results(ecs::World& world)
    {
        for (size_t k = 0; k < probeSlots.size(); ++k)
        {
            ProbeSlot& slot = probeSlots[(nextProbeSlot + k) % probeSlots.size()];
            if (slot.count > 0 && renderer.frame_complete(slot.serial))
                consume_probe_slot(world, slot);
        }
    }

    void PaintMgr::flush_splats(ecs::World& world)
    {
        struct Batch
        {
            const PaintableObject* paintable;
            u32 offset, count;
            u32 tileOffset = 0, tileCount = 0;
            u32 reachOffset = 0;
            math::mat4 model = math::mat4::identity();
        };

        std::vector<Batch> batches;
        splatStaging.clear();
        tileStaging.clear();

        world.view<scene::WorldTransform, PaintableObject>().each(
            [&](ecs::Entity e, scene::WorldTransform& wt, PaintableObject& p)
            {
                if (p.clearing && shaders.clear != graphics::invalid_handle)
                {
                    const u32 size = u32(p.size > 0 ? p.size : globalPaintTextureSize);
                    auto clear = renderer.make_dispatch(shaders.clear);
                    clear.groups = renderer.groups_for(shaders.clear, size, size);
                    renderer.set_dispatch_image(clear, "paintTex", p.paintTexture, graphics::Access::Write);
                    renderer.set_dispatch_image(clear, "displayTex", p.displayTexture, graphics::Access::Write);
                    renderer.submit_dispatch(std::move(clear));
                    ++p.revision;
                }
                p.clearing = false;

                if (!p.nearestReady)
                {
                    const u32 size = u32(p.size > 0 ? p.size : globalPaintTextureSize);
                    auto nearest = renderer.make_dispatch(shaders.nearest);
                    nearest.groups = renderer.groups_for(shaders.nearest, size, size);
                    renderer.set_dispatch_image(nearest, "positionTex", renderer.render_target_texture(p.bakeTarget, 0),
                                                graphics::Access::Read);
                    renderer.set_dispatch_image(nearest, "nearestTex", p.nearestTexture, graphics::Access::Write);
                    renderer.set_dispatch_param(nearest, "extendRadius", extendRadius);
                    renderer.submit_dispatch(std::move(nearest));
                    p.nearestReady = true;
                }

                if (p.pending.empty() && p.pendingLocal.empty() && p.presses.empty())
                    return;

                const math::mat4 toLocal = math::inverse(wt.matrix);
                const float scale = math::length(math::transform_dir(toLocal, {1, 0, 0}));

                const u32 offset = u32(splatStaging.size());
                const auto stage = [&](const Splat& s)
                {
                    const math::vec3 pos =
                        math::transform_point(toLocal, {s.positionSize.x, s.positionSize.y, s.positionSize.z});
                    const math::vec3 n = math::normalize(
                        math::transform_dir(toLocal, {s.normalFalloff.x, s.normalFalloff.y, s.normalFalloff.z}));

                    const math::vec3 sd = math::transform_dir(toLocal, {s.stamp.x, s.stamp.y, s.stamp.z});
                    splatStaging.push_back({
                        {pos.x, pos.y, pos.z, s.positionSize.w * scale},
                        {n.x, n.y, n.z, s.normalFalloff.w},
                        {s.colorStrength.x, s.colorStrength.y, s.colorStrength.z, s.colorStrength.w * scale},
                        {sd.x, sd.y, sd.z, s.stamp.w},
                    });
                };
                std::for_each(p.pending.begin(), p.pending.end(), stage);

                if (onSplats && splatStaging.size() > offset)
                    onSplats(e, {splatStaging.data() + offset, splatStaging.size() - offset});
                splatStaging.insert(splatStaging.end(), p.pendingLocal.begin(), p.pendingLocal.end());
                if (splatStaging.size() > offset)
                    ++p.revision;
                std::for_each(p.presses.begin(), p.presses.end(), stage);

                Batch batch{.paintable = &p, .offset = offset, .count = u32(splatStaging.size()) - offset,
                            .model = wt.matrix};
                p.pending.clear();
                p.pendingLocal.clear();
                p.presses.clear();
                if (p.tiles)
                {
                    batch.tileOffset = u32(tileStaging.size());
                    const std::span<const Splat> splats{splatStaging.data() + offset, batch.count};

                    // each tile only goes through the splats that reach it
                    std::vector<u32> reaching;
                    std::vector<u32> firsts;
                    for (u32 t = 0; t < u32(p.tiles->size()); ++t)
                    {
                        const PaintTile& tile = (*p.tiles)[t];
                        if (tile.min.x > tile.max.x)
                            continue;

                        const size_t first = reaching.size();
                        for (u32 i = 0; i < batch.count; ++i)
                            if (touches(tile, splats[i]))
                                reaching.push_back(offset + i);
                        if (reaching.size() == first)
                            continue;
                        tileStaging.push_back(t);
                        firsts.push_back(u32(first));
                    }
                    batch.tileCount = u32(firsts.size());
                    if (batch.tileCount == 0)
                        return;

                    firsts.push_back(u32(reaching.size()));
                    batch.reachOffset = u32(tileStaging.size());
                    const u32 listStart = batch.reachOffset + u32(firsts.size());
                    for (const u32 first : firsts)
                        tileStaging.push_back(listStart + first);
                    tileStaging.insert(tileStaging.end(), reaching.begin(), reaching.end());
                }
                batches.push_back(batch);
            });

        if (batches.empty())
            return;

        const size_t bytes = splatStaging.size() * sizeof(Splat);
        if (splatBuffer == graphics::invalid_handle)
            splatBuffer =
                renderer.create_buffer({std::max(bytes, 64 * sizeof(Splat)), graphics::BufferUsage::Storage, {}});
        else if (renderer.buffer_size(splatBuffer) < bytes)
            renderer.resize_buffer(splatBuffer, bytes * 2);
        renderer.update_buffer(splatBuffer, 0, {reinterpret_cast<const byte*>(splatStaging.data()), bytes});

        if (tileStaging.empty())
            tileStaging.push_back(0);
        ensure_buffer(tileBuffer, tileStaging.size() * sizeof(u32));
        renderer.update_buffer(tileBuffer, 0, {reinterpret_cast<const byte*>(tileStaging.data()),
                                               tileStaging.size() * sizeof(u32)});

        float tallies = 0.0f;
        for (const Splat& s : splatStaging)
            tallies = std::max(tallies, s.colorStrength.z);
        const u32 tallyCount = u32(tallies);
        if (noGains == graphics::invalid_handle)
            ensure_buffer(noGains, 0);
        const graphics::BufferHandle gains = tallyCount > 0 ? free_gain_slot(tallyCount).buffer : noGains;

        double tiles = 0.0;
        for (const Batch& b : batches)
        {
            const PaintableObject& p = *b.paintable;
            const u32 size = u32(p.size > 0 ? p.size : globalPaintTextureSize);
            tiles += double(b.tileCount);
            const auto target_tiles = [&](graphics::ComputeDispatch& d, graphics::ComputeShaderHandle shader)
            {
                d.groups = b.tileCount > 0 ? renderer.groups_for(shader, b.tileCount * u32(tile_texels), u32(tile_texels))
                                           : renderer.groups_for(shader, size, size);
                renderer.set_dispatch_buffer(d, "Tiles", tileBuffer, graphics::Access::Read);
                renderer.set_dispatch_param(d, "tileCount", b.tileCount);
                renderer.set_dispatch_param(d, "tileOffset", b.tileOffset);
            };
            const graphics::TextureHandle position = renderer.render_target_texture(p.bakeTarget, 0);
            const graphics::TextureHandle normal = renderer.render_target_texture(p.bakeTarget, 1);

            auto splat = renderer.make_dispatch(shaders.splat);
            target_tiles(splat, shaders.splat);
            renderer.set_dispatch_buffer(splat, "Splats", splatBuffer, graphics::Access::Read);
            renderer.set_dispatch_image(splat, "paintTex", p.paintTexture, graphics::Access::ReadWrite);
            renderer.set_dispatch_image(splat, "positionTex", position, graphics::Access::Read);
            renderer.set_dispatch_image(splat, "normalTex", normal, graphics::Access::Read);
            renderer.set_dispatch_param(splat, "splatOffset", b.offset);
            renderer.set_dispatch_param(splat, "splatCount", b.count);
            renderer.set_dispatch_param(splat, "reachOffset", b.reachOffset);
            renderer.set_dispatch_image(splat, "stampTex", stampAtlas, graphics::Access::Read);
            renderer.set_dispatch_param(splat, "stampCellSize", stampCellSize);
            renderer.set_dispatch_param(splat, "stampColumns", stampColumns);
            renderer.set_dispatch_param(splat, "floorCos", angles.floorCos);
            renderer.set_dispatch_param(splat, "ceilingCos", angles.ceilingCos);
            renderer.set_dispatch_param(splat, "wallTurnCos", angles.wallTurnCos);
            renderer.set_dispatch_param(splat, "threshold", coverageThreshold);
            renderer.set_dispatch_param(splat, "pressLeast", coverageThreshold + pressMargin);
            renderer.set_dispatch_buffer(splat, "Gains", gains, graphics::Access::ReadWrite);
            renderer.set_dispatch_param(splat, "tallyCount", tallyCount);
            renderer.set_dispatch_param(splat, "minY", paintMinY);
            renderer.set_dispatch_param(splat, "maxY", paintMaxY);
            renderer.set_dispatch_param(splat, "countFloorCos", countFloorCos);
            renderer.set_dispatch_param(splat, "fromAbove", u32(countFromAbove));
            renderer.set_dispatch_param(splat, "areaScale", gain_area_scale);
            renderer.set_dispatch_param(splat, "model", b.model);
            renderer.submit_dispatch(std::move(splat));

            auto extend = renderer.make_dispatch(shaders.extend);
            target_tiles(extend, shaders.extend);
            renderer.set_dispatch_image(extend, "paintTex", p.paintTexture, graphics::Access::Read);
            renderer.set_dispatch_image(extend, "nearestTex", p.nearestTexture, graphics::Access::Read);
            renderer.set_dispatch_image(extend, "displayTex", p.displayTexture, graphics::Access::Write);
            renderer.submit_dispatch(std::move(extend));
        }
        prof::Profiler::get().count("paint_tiles", tiles);
    }

    void PaintMgr::queue_beside(ecs::World& world, const physics::PhysicsWorld& physics, const PaintProbe& probe,
                                ecs::Entity owner, const physics::CastHit& middle, std::vector<AreaQuery>& areas) const
    {
        std::vector<physics::Overlap> touched;
        physics.overlap_sphere(world, middle.point, probe.radius, touched, {.mask = probe.mask, .ignore = owner});
        const math::vec3 up = middle.normal;
        const size_t first = areas.size() - 1;
        for (const physics::Overlap& near : touched)
        {
            const PaintableObject* paintable = near.entity == middle.entity ? nullptr : resolvePaintable(near.entity);
            if (!paintable || !paintable->geometry || paintable->bakeTarget == graphics::invalid_handle ||
                std::any_of(areas.begin() + std::ptrdiff_t(first), areas.end(),
                            [&](const AreaQuery& q) { return q.paintable == paintable; }))
                continue;
            math::mat4 inside = math::mat4::identity();
            world.view<scene::WorldTransform, PaintableObject>().each(
                [&](ecs::Entity, scene::WorldTransform& place, PaintableObject& p)
                {
                    if (&p == paintable)
                        inside = math::inverse(place.matrix);
                });
            const float scale = math::length(math::transform_dir(inside, {1, 0, 0}));
            const math::vec3 center = math::transform_point(inside, middle.point);
            const math::vec3 normal = math::normalize(math::transform_dir(inside, up));
            areas.push_back({paintable,
                             {{center.x, center.y, center.z, probe.radius * scale},
                              {normal.x, normal.y, normal.z, probe.height * scale}},
                             owner,
                             true});
        }
    }

    void PaintMgr::queue_probes(ecs::World& world, const physics::PhysicsWorld& physics)
    {
        struct Query
        {
            const PaintableObject* paintable;
            math::vec2 uv;
            ecs::Entity owner;
        };

        std::vector<Query> queries;
        std::vector<AreaQuery> areas;

        world.view<PaintProbe>().each(
            [&](ecs::Entity e, PaintProbe& probe)
            {
                auto miss = [&] { probe.result = {}; };
                auto lost = [&]
                {
                    miss();
                    probe.around = {};
                };

                const auto* wt = world.try_get<scene::WorldTransform>(e);
                const auto* t = world.try_get<scene::Transform>(e);
                const math::mat4 m = wt ? wt->matrix : (t ? t->matrix() : math::mat4::identity());
                const math::vec3 origin = math::transform_point(m, probe.offset);

                const auto hit = physics.raycast(world, origin, math::normalize(probe.direction), probe.distance,
                                                 {.mask = probe.mask, .ignore = e});
                if (!hit || hit->triangle == UINT32_MAX || !resolvePaintable)
                    return lost();

                const PaintableObject* paintable = resolvePaintable(hit->entity);
                const auto* collider = world.try_get<physics::Collider>(hit->entity);
                const physics::TriangleMesh* mesh = collider ? physics.mesh(collider->mesh.id) : nullptr;
                if (!paintable || !paintable->geometry || !mesh)
                    return lost();

                u32 a, b, c;
                mesh->triangle_indices(hit->triangle, a, b, c);
                const auto& uv = paintable->geometry->uv1;
                if (std::max({a, b, c}) >= uv.size())
                    return lost();

                const math::vec3 w = hit->barycentric;
                if (probe.radius > 0.0f && paintable->bakeTarget != graphics::invalid_handle)
                {
                    const auto& at = paintable->geometry->positions;
                    const math::vec3 cross = math::cross(at[b] - at[a], at[c] - at[a]);
                    const auto* place = world.try_get<scene::WorldTransform>(hit->entity);
                    const math::mat4 inside = place ? math::inverse(place->matrix) : math::mat4::identity();
                    const float scale = math::length(math::transform_dir(inside, {1, 0, 0}));
                    if (const float size = math::length(cross); size > 1e-8f)
                    {
                        const bool behind = math::dot(cross, math::transform_dir(inside, hit->normal)) < 0.0f;
                        const float side = behind ? -1.0f : 1.0f;
                        const math::vec3 n = cross * (side / size), center = at[a] * w.x + at[b] * w.y + at[c] * w.z;
                        areas.push_back({paintable,
                                         {{center.x, center.y, center.z, probe.radius * scale},
                                          {n.x, n.y, n.z, probe.height * scale}},
                                         e});
                        queue_beside(world, physics, probe, e, *hit, areas);
                    }
                }
                const math::vec2 at = uv[a] * w.x + uv[b] * w.y + uv[c] * w.z;
                if (at.x < 0.0f)
                    return miss();
                queries.push_back({paintable, at, e});
                probe.result.hit = true;
            });

        {
            prof::Scope scope("ink_areas");
            queue_areas(areas);
        }
        if (queries.empty())
            return;

        std::sort(queries.begin(), queries.end(),
                  [](const Query& l, const Query& r) { return l.paintable < r.paintable; });

        ProbeSlot& slot = probeSlots[nextProbeSlot];
        if (slot.count > 0)
            return;
        nextProbeSlot = (nextProbeSlot + 1) % u32(probeSlots.size());

        queryStaging.clear();
        slot.owners.clear();
        for (const Query& q : queries)
        {
            queryStaging.push_back(q.uv);
            slot.owners.push_back(q.owner);
        }

        const size_t bytes = queryStaging.size() * sizeof(math::vec2);
        ensure_buffer(slot.queryBuffer, bytes);
        ensure_buffer(slot.resultBuffer, bytes, graphics::BufferUsage::Storage | graphics::BufferUsage::Readback);
        renderer.update_buffer(slot.queryBuffer, 0, {reinterpret_cast<const byte*>(queryStaging.data()), bytes});

        for (size_t i = 0; i < queries.size();)
        {
            size_t j = i;
            while (j < queries.size() && queries[j].paintable == queries[i].paintable)
                ++j;

            auto d = renderer.make_dispatch(shaders.query);
            d.groups = renderer.groups_for(shaders.query, u32(j - i), 1);
            renderer.set_dispatch_buffer(d, "Queries", slot.queryBuffer, graphics::Access::Read);
            renderer.set_dispatch_buffer(d, "Results", slot.resultBuffer, graphics::Access::Write);
            renderer.set_dispatch_image(d, "displayTex", queries[i].paintable->displayTexture, graphics::Access::Read);
            renderer.set_dispatch_param(d, "queryOffset", u32(i));
            renderer.set_dispatch_param(d, "queryCount", u32(j - i));
            renderer.submit_dispatch(std::move(d));
            i = j;
        }

        slot.count = u32(queries.size());
        slot.serial = renderer.frame_serial();
    }
}
