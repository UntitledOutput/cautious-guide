#include "game/components/map.hpp"

#include "core/ecs.hpp"
#include "core/components/transform.hpp"
#include "graphics/model.hpp"
#include "scene/render_system.hpp"
#include "core/components/hierarchy.hpp"
#include <core/hierarchy.hpp>

#include "loaders/bfres/sarc.hpp"

void setup_map(Engine& engine, ecs::Entity map, fx::PaintMgr& paint) {

    std::string mapId = "Fld_Crank00";

    var archive = static_cast<SarcArchive*>(engine.filesystem().read_file_auto("assets/"+mapId+".szs"));

    const SarcFile* entry = archive->find("Output.bfres");

    const BfresModel animModel = entry->get_bfres()->parse();
    var mapModelHandle = engine.models().generate(entry->get_bfres()->models[0].name, animModel.models[0]);

    scene::Transform gt;
    gt.scale *= 0.8ft;
    //gt.rotation = math::from_euler(math::vec3{0, math::radians(180),0});
    var model = scene::spawn_model(engine.world(), mapModelHandle, gt);
    // the game's own collision, baked with the same transform as the visual model
    const KclFile* kcl = archive->find(mapId+".kcl")->get_kcl();
    const math::mat4 m = gt.matrix();
    std::vector<math::vec3> kclVerts = kcl->positions;
    for (auto& v : kclVerts)
        v = math::transform_point(m, v);

    var ground = engine.world().create();
    engine.world().add<scene::Transform>(ground);
    var& kc = engine.world().add<physics::Collider>(ground);
    kc.shape = physics::ShapeType::Mesh;
    kc.mesh.id = engine.physics().meshes().add(std::move(kclVerts), kcl->indices, kcl->attributes);
    kc.layer = 1 << 0; // L_Ground
    engine.world().add<Map>(ground).model = model;

    const var& asset = engine.models().get(mapModelHandle);
    var& paintable = engine.world().add<fx::PaintableObject>(model, paint.create_paintable(asset));

    var& r = engine.renderer();
    for (var mat : asset.materials)
    {
        r.set_material_param(mat, "usePaintMap", 1);
        r.set_material_texture(mat, "paintMap", paintable.displayTexture);
        for (int i = 0; i < 4; ++i)
            r.set_material_param(mat, "paintColor" + std::to_string(i), paint.paintColors[i]);
    }
}
