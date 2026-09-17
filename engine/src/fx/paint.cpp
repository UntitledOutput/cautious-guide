#include "fx/paint.hpp"

#include "scene/transform.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fx
{
    namespace
    {
        constexpr float coverage_floor_cos = 0.5f;
    }

    PaintMgr::PaintMgr(graphics::RenderMgr& _renderer, const PaintShaders& _shaders)
        : renderer(_renderer)
        , shaders(_shaders)
    {
        bakeMaterial = renderer.create_material(shaders.bake);
        renderer.set_material_render_params(bakeMaterial, {.blend = false, .depthWrite = false, .cullBack = false});
        noiseTexture = renderer.white_texture();
        set_stamps({});
    }

    PaintableObject PaintMgr::create_paintable(const graphics::ModelAsset& model, int textureSize)
    {
        const int size = textureSize > 0 ? textureSize : globalPaintTextureSize;
        PaintableObject p;
        p.size = size;

        p.bakeTarget = renderer.create_render_target(
            {size, size, {graphics::PixelFormat::RGBA32F, graphics::PixelFormat::RGBA16F}});

        p.geometry = model.collision;

        const std::vector<byte> blank(size_t(size) * size * 4, 0);
        p.paintTexture =
            renderer.create_texture({size, size, blank, graphics::PixelFormat::R32Uint, false, false, true, true});
        p.displayTexture =
            renderer.create_texture({size, size, blank, graphics::PixelFormat::RG8, false, false, true, true});

        for (const auto& part : model.parts)
        {
            graphics::DrawCall dc{.mesh = part.mesh, .material = bakeMaterial, .target = p.bakeTarget};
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

        return p;
    }

    void release_paintable(graphics::RenderMgr& renderer, PaintableObject& p)
    {
        renderer.destroy_render_target(p.bakeTarget);
        renderer.destroy_texture(p.paintTexture);
        renderer.destroy_texture(p.displayTexture);
        p.bakeTarget = graphics::invalid_handle;
        p.paintTexture = graphics::invalid_handle;
        p.displayTexture = graphics::invalid_handle;
        p.pending.clear();
        p.geometry.reset();
    }

    PaintCoverage PaintMgr::count_coverage(const PaintableObject& p)
    {
        PaintCoverage out;
        if (p.bakeTarget == graphics::invalid_handle || p.paintTexture == graphics::invalid_handle)
            return out;

        const int side = p.size > 0 ? p.size : globalPaintTextureSize;
        const size_t texels = size_t(side) * size_t(side);
        std::vector<std::uint32_t> paint(texels);
        std::vector<float> positions(texels * 4);
        std::vector<std::uint16_t> normals(texels * 4);
        renderer.read_texture(p.paintTexture, {reinterpret_cast<byte*>(paint.data()), paint.size() * sizeof(std::uint32_t)});
        renderer.read_texture(renderer.render_target_texture(p.bakeTarget, 0),
                              {reinterpret_cast<byte*>(positions.data()), positions.size() * sizeof(float)});
        renderer.read_texture(renderer.render_target_texture(p.bakeTarget, 1),
                              {reinterpret_cast<byte*>(normals.data()), normals.size() * sizeof(std::uint16_t)});

        const auto half_to_float = [](std::uint16_t h)
        {
            const std::uint32_t sign = std::uint32_t(h & 0x8000u) << 16;
            const std::uint32_t exp = (h >> 10) & 0x1Fu;
            const std::uint32_t man = h & 0x3FFu;
            std::uint32_t bits;
            if (exp == 0)
                bits = sign;
            else if (exp == 31)
                bits = sign | 0x7F800000u | (man << 13);
            else
                bits = sign | ((exp + 112u) << 23) | (man << 13);
            float f;
            std::memcpy(&f, &bits, sizeof f);
            return f;
        };

        for (size_t i = 0; i < texels; ++i)
        {
            if (positions[i * 4 + 3] <= 0.0f)
                continue;
            const float y = positions[i * 4 + 1];
            if (y < paintMinY || y > paintMaxY)
                continue;
            if (half_to_float(normals[i * 4 + 1]) < coverage_floor_cos)
                continue;
            ++out.paintable;
            const std::uint32_t bits = paint[i];
            if ((bits & 0xFFu) < 128u)
                continue;
            const int team = std::clamp(int(float((bits >> 8) & 0xFFu) * 3.0f / 255.0f + 0.5f), 0, 3);
            ++out.teams[size_t(team)];
        }
        return out;
    }

    void PaintMgr::set_stamps(std::span<const graphics::TextureData> stamps)
    {
        const int cell = stampCellSize;
        const int rows = std::max(1, int((stamps.size() + stampColumns - 1) / stampColumns));
        const int w = cell * stampColumns;
        const int h = cell * rows;
        std::vector<byte> atlas(size_t(w) * h * 4, 0);

        stampAspects.clear();
        stampNames.clear();
        for (size_t i = 0; i < stamps.size(); ++i)
        {
            const auto& t = stamps[i];
            stampNames[t.name] = int(i);
            stampAspects.push_back(float(t.height) / float(t.width));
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

    void PaintMgr::apply_paint(PaintableObject& paintable, math::vec3 position, math::vec3 normal, int color,
                               float size, int stamp, math::vec3 direction, float heightRange)
    {
        if (position.y < paintMinY || position.y > paintMaxY)
            return;
        if (heightRange <= 0.0f && layerHeight > 0.0f)
            heightRange = layerHeight * 0.5f;
        math::vec4 stampData{0, 0, 0, -1};
        if (stamp >= 0 && stamp < int(stampAspects.size()))
        {
            size *= stampScale;
            const float len = math::length(direction);
            const math::vec3 dir = len > 1e-5f ? direction * (size * stampAspects[stamp] / len) : math::vec3{};
            stampData = {dir.x, dir.y, dir.z, float(stamp)};
        }

        paintable.pending.push_back({
            {position.x, position.y, position.z, size},
            {normal.x, normal.y, normal.z, paintFalloff},
            {float(color), 1.0f, noiseAmount, heightRange},
            stampData,
        });
    }

    void PaintMgr::flush(ecs::World& world, const physics::PhysicsWorld& physics)
    {
        read_probe_results(world);
        flush_splats(world);
        queue_probes(world, physics);
    }

    void PaintMgr::ensure_buffer(graphics::BufferHandle& buffer, size_t bytes, graphics::BufferUsage usage)
    {
        if (buffer == graphics::invalid_handle)
            buffer = renderer.create_buffer({std::max<size_t>(bytes, 256), usage, {}});
        else if (renderer.buffer_size(buffer) < bytes)
            renderer.resize_buffer(buffer, bytes * 2);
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
        };

        std::vector<Batch> batches;
        splatStaging.clear();

        world.view<scene::WorldTransform, PaintableObject>().each(
            [&](ecs::Entity, scene::WorldTransform& wt, PaintableObject& p)
            {
                if (p.pending.empty())
                    return;

                const math::mat4 toLocal = math::inverse(wt.matrix);
                const float scale = math::length(math::transform_dir(toLocal, {1, 0, 0}));

                const u32 offset = u32(splatStaging.size());
                for (const Splat& s : p.pending)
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
                }

                batches.push_back({&p, offset, u32(p.pending.size())});
                p.pending.clear();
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

        for (const Batch& b : batches)
        {
            const PaintableObject& p = *b.paintable;
            const u32 size = u32(p.size > 0 ? p.size : globalPaintTextureSize);
            const graphics::TextureHandle position = renderer.render_target_texture(p.bakeTarget, 0);
            const graphics::TextureHandle normal = renderer.render_target_texture(p.bakeTarget, 1);

            auto splat = renderer.make_dispatch(shaders.splat);
            splat.groups = renderer.groups_for(shaders.splat, size, size);
            renderer.set_dispatch_buffer(splat, "Splats", splatBuffer, graphics::Access::Read);
            renderer.set_dispatch_image(splat, "paintTex", p.paintTexture, graphics::Access::ReadWrite);
            renderer.set_dispatch_image(splat, "positionTex", position, graphics::Access::Read);
            renderer.set_dispatch_image(splat, "normalTex", normal, graphics::Access::Read);
            renderer.set_dispatch_image(splat, "noiseTex", noiseTexture, graphics::Access::Read);
            renderer.set_dispatch_param(splat, "splatOffset", b.offset);
            renderer.set_dispatch_param(splat, "splatCount", b.count);
            renderer.set_dispatch_param(splat, "noiseScale", noiseScale);
            renderer.set_dispatch_image(splat, "stampTex", stampAtlas, graphics::Access::Read);
            renderer.set_dispatch_param(splat, "stampCellSize", stampCellSize);
            renderer.set_dispatch_param(splat, "stampColumns", stampColumns);
            renderer.set_dispatch_param(splat, "floorCos", floorCos);
            renderer.set_dispatch_param(splat, "wallCos", wallCos);
            renderer.set_dispatch_param(splat, "overwriteRate", overwriteRate);
            renderer.submit_dispatch(std::move(splat));

            auto extend = renderer.make_dispatch(shaders.extend);
            extend.groups = renderer.groups_for(shaders.extend, size, size);
            renderer.set_dispatch_image(extend, "paintTex", p.paintTexture, graphics::Access::Read);
            renderer.set_dispatch_image(extend, "positionTex", position, graphics::Access::Read);
            renderer.set_dispatch_image(extend, "displayTex", p.displayTexture, graphics::Access::Write);
            renderer.set_dispatch_param(extend, "extendRadius", extendRadius);
            renderer.submit_dispatch(std::move(extend));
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

        world.view<PaintProbe>().each(
            [&](ecs::Entity e, PaintProbe& probe)
            {
                auto miss = [&] { probe.result = {}; };

                const auto* wt = world.try_get<scene::WorldTransform>(e);
                const auto* t = world.try_get<scene::Transform>(e);
                const math::mat4 m = wt ? wt->matrix : (t ? t->matrix() : math::mat4::identity());
                const math::vec3 origin = math::transform_point(m, probe.offset);

                const auto hit = physics.raycast(world, origin, math::normalize(probe.direction), probe.distance,
                                                 {.mask = probe.mask, .ignore = e});
                if (!hit || hit->triangle == UINT32_MAX || !resolvePaintable)
                    return miss();

                const PaintableObject* paintable = resolvePaintable(hit->entity);
                const auto* collider = world.try_get<physics::Collider>(hit->entity);
                const physics::TriangleMesh* mesh = collider ? physics.mesh(collider->mesh.id) : nullptr;
                if (!paintable || !paintable->geometry || !mesh)
                    return miss();

                u32 a, b, c;
                mesh->triangle_indices(hit->triangle, a, b, c);
                const auto& uv = paintable->geometry->uv1;
                if (std::max({a, b, c}) >= uv.size())
                    return miss();

                const math::vec3 w = hit->barycentric;
                const math::vec2 at = uv[a] * w.x + uv[b] * w.y + uv[c] * w.z;
                if (at.x < 0.0f)
                    return miss();
                queries.push_back({paintable, at, e});
                probe.result.hit = true;
            });

        if (queries.empty())
            return;

        std::sort(queries.begin(), queries.end(),
                  [](const Query& l, const Query& r) { return l.paintable < r.paintable; });

        ProbeSlot& slot = probeSlots[nextProbeSlot];
        nextProbeSlot = (nextProbeSlot + 1) % u32(probeSlots.size());
        if (slot.count > 0)
            consume_probe_slot(world, slot);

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
