#include "game/components/map.hpp"

#include "core/ecs.hpp"
#include "core/components/transform.hpp"
#include "graphics/model.hpp"
#include "scene/render_system.hpp"
#include "core/components/hierarchy.hpp"
#include <core/hierarchy.hpp>

#include "game/game.hpp"
#include "loaders/bfres/sarc.hpp"

namespace
{
    constexpr u16 kcl_grate = 0x4000; // fences and grates: squid and ink pass through

    // grate render meshes stay out of the paint bake, so splats can't land on them
    void exclude_grates_from_paint(graphics::ModelData& data, const KclFile& kcl)
    {
        // two sided copy so a ray from either side of a render face finds the kcl under it
        std::vector<u32> idx = kcl.indices;
        std::vector<u16> attr = kcl.attributes;
        const size_t n = idx.size();
        for (size_t i = 0; i < n; i += 3)
        {
            idx.insert(idx.end(), {idx[i], idx[i + 2], idx[i + 1]});
            attr.push_back(attr[i / 3]);
        }
        const physics::TriangleMesh mesh(kcl.positions, std::move(idx), std::move(attr));

        std::vector<math::mat4> world(data.nodes.size());
        for (size_t i = 0; i < data.nodes.size(); ++i)
        {
            const auto& node = data.nodes[i];
            const math::mat4 local =
                math::translate(node.translation) * math::to_mat4(node.rotation) * math::scale(node.scale);
            world[i] = node.parent >= 0 ? world[node.parent] * local : local;
        }

        for (size_t ni = 0; ni < data.nodes.size(); ++ni)
            for (u32 mi : data.nodes[ni].meshes)
            {
                auto& m = data.meshes[mi];

                // a few dozen samples is plenty to tell a fence from a wall
                const size_t step = std::max<size_t>(1, m.indices.size() / 3 / 64) * 3;
                int near = 0, grate = 0;
                for (size_t i = 0; i + 2 < m.indices.size(); i += step)
                {
                    const math::vec3 a = math::transform_point(world[ni], m.positions[m.indices[i]]);
                    const math::vec3 b = math::transform_point(world[ni], m.positions[m.indices[i + 1]]);
                    const math::vec3 c = math::transform_point(world[ni], m.positions[m.indices[i + 2]]);
                    const math::vec3 cr = math::cross(b - a, c - a);
                    const float len = math::length(cr);
                    if (len < 1e-6f)
                        continue;

                    const math::vec3 normal = cr * (1.0f / len);
                    const math::vec3 center = (a + b + c) * (1.0f / 3.0f);
                    std::optional<physics::MeshCastHit> best;
                    for (float side : {1.0f, -1.0f})
                    {
                        auto hit = mesh.cast(center + normal * (2.0f * side), normal * -side, 0.0f, 4.0f);
                        if (hit && (!best || hit->t < best->t))
                            best = hit;
                    }
                    if (best)
                    {
                        ++near;
                        grate += (mesh.attribute(best->triangle) & kcl_grate) != 0;
                    }
                }

                if (near > 0 && grate * 2 > near)
                    m.uvs[1].clear();
            }
    }
} // namespace

void setup_map(Engine& engine, ecs::Entity map, fx::PaintMgr& paint) {

    std::string mapId = "Warehouse00";

    var archive = static_cast<SarcArchive*>(engine.filesystem().read_file_auto("G:/Model/Fld_"+mapId+".szs"));

    const SarcFile* entry = archive->find("Output.bfres");
    const KclFile* kcl = archive->find("Fld_"+mapId + ".kcl")->get_kcl();

    BfresModel mapData = entry->get_bfres()->parse();
    exclude_grates_from_paint(mapData.models[0], *kcl);

    scene::Transform gt;
    gt.scale *= 0.8f;
    //gt.rotation = math::from_euler(math::vec3{0, math::radians(180),0});

    ecs::Entity mainMapModel;
    graphics::ModelHandle mainMapModelHandle;
    var bfres = entry->get_bfres();
    for (int i = 0; i < bfres->models.size(); ++i)
    {

        // hide drc model
        if (bfres->models[i].name.ends_with("_drcmap"))
        {
            continue; // todo: maybe use it in a secondary fra
        }

        var mapModelHandle = engine.models().generate(bfres->models[i].name, mapData.models[i]);
        var model = scene::spawn_model(engine.world(), mapModelHandle, gt);

        // set main model
        if (bfres->models[i].name == "Fld_"+mapId)
        {
            mainMapModel = model;
            mainMapModelHandle = mapModelHandle;
        }

        if (mapData.models[i].animations.size() > 0)
        {

            engine.world().add<Pose>(model);
            var& animator = engine.world().add<Animator>(model);
            for (const auto& skeletal_anim : bfres->skeletalAnims)
            {
                if (skeletal_anim.name.starts_with(bfres->models[i].name))
                {
                    // we have an animation

                    if (skeletal_anim.name.ends_with("_auto"))
                    {
                        // add it to a layer
                        AnimationLayer layer;
                        layer.handler.currentAnimation =
                            AnimationRef::from_name(mapModelHandle, skeletal_anim.name, engine.models());

                        animator.layers.push_back(std::move(layer));
                    }
                }
            }
        }
    }


    // grates go on their own layer so squid form and ink can skip them with a mask
    const math::mat4 m = gt.matrix();
    std::vector<math::vec3> verts[2];
    std::vector<u32> indices[2];
    std::vector<u16> attrs[2];
    for (size_t t = 0; t < kcl->attributes.size(); ++t)
    {
        const int g = (kcl->attributes[t] & kcl_grate) ? 1 : 0;
        for (int k = 0; k < 3; ++k)
        {
            indices[g].push_back(u32(verts[g].size()));
            verts[g].push_back(math::transform_point(m, kcl->positions[kcl->indices[t * 3 + k]]));
        }
        attrs[g].push_back(kcl->attributes[t]);
    }

    const u32 layers[2] = {L_Ground, L_Grate};
    for (int g = 0; g < 2; ++g)
    {
        if (attrs[g].empty())
            continue;
        var collider = engine.world().create();
        engine.world().add<scene::Transform>(collider);
        var& kc = engine.world().add<physics::Collider>(collider);
        kc.shape = physics::ShapeType::Mesh;
        kc.mesh.id = engine.physics().meshes().add(std::move(verts[g]), std::move(indices[g]), std::move(attrs[g]));
        kc.layer = layers[g];
        if (g == 0)
            engine.world().add<Map>(collider).model = mainMapModel; // grates get no Map, so ink hits never paint them
    }

    const var& asset = engine.models().get(mainMapModelHandle);
    var& paintable = engine.world().add<fx::PaintableObject>(mainMapModel, paint.create_paintable(asset));

    // collider from the render mesh so probe triangles line up with the paint UVs
    if (asset.collision)
    {
        std::vector<math::vec3> paintVerts = asset.collision->positions;
        for (auto& v : paintVerts)
            v = math::transform_point(m, v);

        var paintCol = engine.world().create();
        engine.world().add<scene::Transform>(paintCol);
        var& pc = engine.world().add<physics::Collider>(paintCol);
        pc.shape = physics::ShapeType::Mesh;
        pc.mesh.id = engine.physics().create_mesh(std::move(paintVerts), asset.collision->indices);
        pc.layer = 1 << 2; // L_Paint
        engine.world().add<Map>(paintCol).model = mainMapModel; // resolvePaintable looks for Map
    }


    var& r = engine.renderer();
    for (var mat : asset.materials)
    {
        r.set_material_param(mat, "usePaintMap", 1);
        r.set_material_texture(mat, "paintMap", paintable.displayTexture);
        for (int i = 0; i < 4; ++i)
            r.set_material_param(mat, "paintColor" + std::to_string(i), paint.paintColors[i]);
    }

    // setup sky
    var skyArchive = static_cast<SarcArchive*>(engine.filesystem().read_file_auto("G:/Model/VR_SkyDaytime00.szs"));

    const SarcFile* skyEntry = skyArchive->find("Output.bfres");
    var skyBfres = skyEntry->get_bfres();
    var skyModelHandle = engine.models().generate(skyBfres->models[0].name, skyBfres->parse().models[0]);
    var model = scene::spawn_model(engine.world(), skyModelHandle);
}
