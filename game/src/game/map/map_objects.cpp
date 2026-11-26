#include "animation/animator.hpp"
#include "animation/pose.hpp"
#include "ecs/world.hpp"
#include "formats/bfres/bfres_file.hpp"
#include "formats/kcl.hpp"
#include "formats/sarc.hpp"
#include "game/game.hpp"
#include "game/map/map.hpp"
#include "game/map/map_scene.hpp"
#include "graphics/model.hpp"
#include "map_internal.hpp"
#include "scene/hierarchy.hpp"
#include "scene/render_system.hpp"
#include "scene/transform.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <initializer_list>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

void exclude_grates_from_paint(graphics::ModelData& data, const KclFile& kcl)
{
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

namespace
{
    struct ObjectAsset
    {
        graphics::ModelHandle model = graphics::invalid_model;
        const KclFile* kcl = nullptr;
    };

    std::vector<std::string> model_candidates(const MapObject& o)
    {
        std::vector<std::string> out;
        if (!o.modelName.empty())
            out.push_back(o.modelName);
        out.push_back(o.unitName);
        const size_t us = o.unitName.rfind('_');
        if (us != std::string::npos && us + 1 < o.unitName.size() &&
            std::all_of(o.unitName.begin() + us + 1, o.unitName.end(), [](unsigned char c) { return std::isdigit(c); }))
            out.push_back(o.unitName.substr(0, us));
        return out;
    }

    const SarcArchive* find_model_archive(Engine& engine, const std::string& name, StageResources& resources)
    {
        const std::string loose = "G:/Model/" + name + ".szs";
        if (std::filesystem::exists(engine.filesystem().resolve_path(loose)))
        {
            resources.archives.push_back(loose);
            return static_cast<SarcArchive*>(engine.filesystem().read_file_auto(loose));
        }
        for (const char* path : {"G:/Pack/Obj.pack", "G:/Pack/ObjSmall.pack", "G:/Pack/Enemy.pack"})
        {
            auto pack = static_cast<SarcArchive*>(engine.filesystem().read_file_auto(path));
            if (const SarcFile* f = pack->find("Model/" + name + ".szs"))
                return f->get_archive();
        }
        return nullptr;
    }

    MapObjectPrefab prefetch_object(Engine& engine, const MapObject& o, StageResources& resources)
    {
        MapObjectPrefab prefab;
        prefab.unitName = o.unitName;
        for (const auto& name : model_candidates(o))
        {
            const SarcArchive* archive = find_model_archive(engine, name, resources);
            if (!archive)
                continue;
            const SarcFile* entry = archive->find("Output.bfres");
            if (!entry)
                continue;

            auto bfres = entry->get_bfres();
            BfresModel data = bfres->parse();
            if (data.models.empty())
                continue;

            size_t pick = 0;
            for (size_t i = 0; i < bfres->models.size() && i < data.models.size(); ++i)
                if (bfres->models[i].name == o.unitName)
                {
                    pick = i;
                    break;
                }

            prefab.data = std::move(data.models[pick]);
            if (const SarcFile* k = archive->find(o.unitName + ".kcl"))
                prefab.kcl = k->get_kcl();
            else if (const SarcFile* k2 = archive->find(name + ".kcl"))
                prefab.kcl = k2->get_kcl();
            prefab.valid = true;
            return prefab;
        }
        return prefab;
    }

    void add_object_collision(Engine& engine, const KclFile& kcl, const math::mat4& m, StageResources& resources)
    {
        std::vector<math::vec3> verts;
        std::vector<u32> idx;
        std::vector<u16> attrs;
        for (size_t t = 0; t < kcl.attributes.size(); ++t)
        {
            for (int k = 0; k < 3; ++k)
            {
                idx.push_back(u32(verts.size()));
                verts.push_back(math::transform_point(m, kcl.positions[kcl.indices[t * 3 + k]]));
            }
            attrs.push_back(kcl.attributes[t]);
        }
        auto collider = engine.world().create();
        engine.world().add<scene::Transform>(collider);
        auto& kc = engine.world().add<physics::Collider>(collider);
        kc.shape = physics::ShapeType::Mesh;
        kc.mesh.id = engine.physics().meshes().add(std::move(verts), std::move(idx), std::move(attrs));
        resources.collisionMeshes.push_back(kc.mesh.id);
        kc.layer = L_Ground;
    }
}

void generate_map_object(Engine& engine, MapObjectPrefab& prefab, StageResources& resources)
{
    if (!prefab.valid || prefab.model != graphics::invalid_model)
        return;
    prefab.model = engine.models().generate(prefab.unitName, prefab.data);
    resources.models.push_back(prefab.model);
    prefab.data = {};
}

std::vector<MapObjectPrefab> prefetch_map_objects(Engine& engine, const MapScene& mapScene,
                                                  std::initializer_list<std::string_view> layers,
                                                  StageResources& resources)
{
    std::vector<MapObjectPrefab> out;
    std::unordered_map<std::string, size_t> seen;
    for (const MapObject* o : mapScene.objects_in(layers))
    {
        if (o->unitName.starts_with("Fld_") || seen.contains(o->unitName))
            continue;
        seen.emplace(o->unitName, out.size());
        MapObjectPrefab prefab;
        try
        {
            prefab = prefetch_object(engine, *o, resources);
        }
        catch (const std::exception& e)
        {
            std::cout << "map: " << o->unitName << " failed: " << e.what() << "\n";
            prefab.unitName = o->unitName;
        }
        if (!prefab.valid)
            std::cout << "map: no model for " << o->unitName << "\n";
        out.push_back(std::move(prefab));
    }
    return out;
}

void spawn_map_objects(Engine& engine, const MapScene& mapScene, std::initializer_list<std::string_view> layers,
                       std::vector<MapObjectPrefab>& prefabs, StageResources& resources)
{
    std::unordered_map<std::string, ObjectAsset> cache;
    for (MapObjectPrefab& prefab : prefabs)
    {
        generate_map_object(engine, prefab, resources);
        ObjectAsset asset;
        asset.model = prefab.model;
        asset.kcl = prefab.model != graphics::invalid_model ? prefab.kcl : nullptr;
        cache.emplace(prefab.unitName, asset);
    }

    for (const MapObject* o : mapScene.objects_in(layers))
    {
        if (o->unitName.starts_with("Fld_"))
            continue;

        auto it = cache.find(o->unitName);
        if (it == cache.end() || it->second.model == graphics::invalid_model)
            continue;
        scene::Transform t;
        t.position = o->position;
        t.rotation = math::from_euler(
            {math::radians(o->rotationDeg.x), math::radians(o->rotationDeg.y), math::radians(o->rotationDeg.z)});
        t.scale = o->scale;
        auto obj = scene::spawn_model(engine.world(), it->second.model, t);
        engine.world().get<ModelRenderer>(obj).castShadow = false;
        if (it->second.kcl)
            add_object_collision(engine, *it->second.kcl, t.matrix(), resources);
    }
}
