#include "game/player/player_loadout.hpp"

#include "animation/animation_system.hpp"
#include "animation/animator.hpp"
#include "animation/pose.hpp"
#include "core/engine.hpp"
#include "core/strings.hpp"
#include "debug/debug_ui.hpp"
#include "formats/bfres/bfres_file.hpp"
#include "formats/sarc.hpp"
#include "fx/particle.hpp"
#include "game/free_cam.hpp"
#include "game/game.hpp"
#include "game/map/map.hpp"
#include "game/paint.hpp"
#include "game/player/player.hpp"
#include "game/states/game_state.hpp"
#include "game/weapons/weapon_params.hpp"
#include "graphics/camera.hpp"
#include "graphics/primitive.hpp"
#include "physics/world.hpp"
#include "scene/hierarchy.hpp"
#include "scene/render_system.hpp"
#include "scene/transform_system.hpp"

#include <imgui.h>
#include <SDL.h>

#include <string>
#include <utility>
#include <vector>

void give_instance_materials(Engine& engine, ecs::Entity e)
{
    auto* mr = engine.world().try_get<ModelRenderer>(e);
    if (!mr)
        return;
    if (mr->ownsOverrides)
        for (graphics::MaterialHandle m : mr->overrides)
            engine.renderer().destroy_material(m);
    const auto& slots = engine.models().get(mr->model).materials;
    mr->overrides.assign(slots.size(), graphics::invalid_material);
    for (size_t i = 0; i < slots.size(); ++i)
        mr->overrides[i] = engine.renderer().clone_material(slots[i]);
    mr->ownsOverrides = true;
}

const SarcFile* get_sarc_file(Engine& engine, std::string path)
{
    auto gStart = false;
    if (path.substr(0, 3) == "G:/")
    {
        gStart = true;
        path = path.substr(3);
    }

    auto splitPath = util::split(path, ':');
    auto main_path = splitPath[0];

    if (gStart)
        main_path = "G:/" + main_path;

    auto archive = (SarcArchive*)engine.filesystem().read_file_auto(main_path);

    if (splitPath.size() == 3)
        return &archive->require(splitPath[1]).get_archive()->require(splitPath[2]);
    return &archive->require(splitPath[1]);
}

ecs::Entity spawn_on_skeleton(Engine& engine, graphics::ModelHandle handle, ecs::Entity body,
                              const std::vector<std::pair<std::string, std::string>>& remap = {}, bool mirrorX = false)
{
    auto transform = engine.world().get<scene::Transform>(body);
    auto& w = engine.world();
    auto e = scene::spawn_model(w, handle);
    scene::attach(w, e, body);
    animation::bind_pose_follower(w, engine.models(), e, body, remap, mirrorX);
    return e;
}

void mirror_model_x(graphics::ModelData& data)
{
    const math::mat4 flip = math::scale(math::vec3{-1.0f, 1.0f, 1.0f});
    for (auto& m : data.meshes)
    {
        for (auto& p : m.positions)
            p.x = -p.x;
        for (auto& n : m.normals)
            n.x = -n.x;
        for (auto& t : m.tangents)
            t = {-t.x, t.y, t.z, -t.w};
        for (size_t i = 0; i + 2 < m.indices.size(); i += 3)
            std::swap(m.indices[i + 1], m.indices[i + 2]);
    }

    for (auto& n : data.nodes)
    {
        n.translation.x = -n.translation.x;
        n.rotation = {n.rotation.x, -n.rotation.y, -n.rotation.z, n.rotation.w};
    }
    for (auto& s : data.skins)
        for (auto& ib : s.inverseBind)
            ib = flip * ib * flip;
}

graphics::ModelHandle load_pack_model(Engine& engine, const SarcArchive& pack, const std::string& name,
                                      const std::string& animName = "")
{
    const SarcFile& entry = pack.require("Model/" + name + ".szs").get_archive()->require("Output.bfres");
    const SarcFile* anim =
        animName.empty() ? nullptr : &pack.require("Model/" + animName + ".szs").get_archive()->require("Output.bfres");

    const BfresModel data = anim ? anim->get_bfres()->parse(entry.get_bfres()) : entry.get_bfres()->parse();
    return engine.models().generate(name, data.models[0]);
}

graphics::ModelHandle load_model(Engine& engine, const std::string& path, bool mirrorX = false)
{
    auto archive = static_cast<SarcArchive*>(engine.filesystem().read_file_auto(path));
    const SarcFile& entry = archive->require("Output.bfres");
    BfresModel data = entry.get_bfres()->parse();

    std::string key = entry.get_bfres()->models[0].name;
    if (mirrorX)
    {
        mirror_model_x(data.models[0]);
        key += "_mirrored";
    }
    return engine.models().generate(key, data.models[0]);
}

graphics::ModelHandle load_pack_model_named(Engine& engine, const SarcArchive& pack, const std::string& arcName,
                                            const std::string& modelName)
{
    const SarcFile& entry = pack.require("Model/" + arcName + ".szs").get_archive()->require("Output.bfres");
    const BfresModel data = entry.get_bfres()->parse();
    const auto& names = entry.get_bfres()->models;
    for (size_t i = 0; i < names.size() && i < data.models.size(); ++i)
        if (names[i].name == modelName)
            return engine.models().generate(modelName, data.models[i]);
    return engine.models().generate(names[0].name, data.models[0]);
}

void warm_player_packs(Engine& engine)
{
    auto archive = static_cast<SarcArchive*>(engine.filesystem().read_file_auto("G:/Pack/Player.pack"));
    for (const char* name : {"Model/Player00.szs", "Model/Player00_anim.szs"})
        if (const SarcFile* f = archive ? archive->find(name) : nullptr)
            if (const SarcFile* bfres = f->get_archive()->find("Output.bfres"))
                bfres->get_bfres();
    engine.filesystem().read_file_auto("G:/Pack/Weapon.pack");
}

void switch_weapon(Engine& engine, ecs::Entity playerEntity, const std::string& name)
{
    auto& w = engine.world();
    auto& player = w.get<Player>(playerEntity);
    auto* weapon = w.try_get<Weapon>(player.weapon);
    const WeaponInfo* info = find_weapon(engine, name);
    if (!weapon || !info)
        return;

    auto wpnArchive = static_cast<SarcArchive*>(engine.filesystem().read_file_auto("G:/Pack/Weapon.pack"));
    if (wpnArchive && wpnArchive->find("Model/" + info->arcName + ".szs"))
    {
        if (weapon->model != ecs::null_entity)
        {
            std::erase(player.outfit, weapon->model);
            scene::destroy_recursive(w, weapon->model);
        }
        const auto bodyHandle = w.get<ModelRenderer>(player.model).model;
        auto model = scene::spawn_model(w, load_pack_model_named(engine, *wpnArchive, info->arcName, info->modelName));
        scene::attach(w, model, player.model, scene::find_node(engine.models(), bodyHandle, "weapon"));
        give_instance_materials(engine, model);
        player.outfit.push_back(model);
        weapon->model = model;
    }

    apply_weapon_params(engine, *weapon, player, name);

    const std::string cls = weapon_anim_class(info->type);
    if (cls != player.weaponClass)
    {
        player.weaponClass = cls;
        w.remove<Animator>(player.model);
        w.remove<Pose>(player.model);
        setup_player_animator(engine, player.model, cls);
    }

    weapon->chargeTime = 0.0f;
    weapon->wasHeld = false;
}

void give_player_weapon(SplatGame& game_, Engine& engine, ecs::Entity& playerEntity)
{
    auto emitter = engine.world().create();
    auto& pe = engine.world().add<fx::ParticleEmitter>(emitter, game_.particles->create_emitter(10000));
    pe.size = 0.5f;
    pe.collisionMask = L_Ground;
    pe.bounce = 0.0f;
    pe.maxBounces = 99;
    pe.collide = true;
    pe.lifetimeLoss = 1.0f;
    pe.collisionRadius = pe.size;
    pe.lifetime = 1.0f;
    pe.gravity = {0, -3600, 0, 0};
    pe.renderType = fx::Mesh;
    pe.mesh = get_primitive_mesh(PrimitiveType::Sphere, engine);
    auto& ink = engine.world().add<InkEmitter>(emitter, InkEmitter{.color = 0, .splatSize = 0.5f});
    for (int i = 1; i <= 6; ++i)
        if (int s = game_.paint->stamp_index("Shot01_" + std::to_string(i)); s >= 0)
            ink.stamps.push_back(s);

    auto weaponEntity = engine.world().create();
    auto& weapon = engine.world().add<Weapon>(weaponEntity);
    weapon.paintEmitter = emitter;

    auto& player = engine.world().get<Player>(playerEntity);
    player.weapon = weaponEntity;

    player.jumpSpeed = 125;
    player.gravity = 400;
    apply_weapon_params(engine, weapon, player, "Shot_First_00");
}

ecs::Entity setup_player(SplatGame& game_, Engine& engine, bool local, int team)
{
    auto playerEntity = engine.world().create();
    auto& playerTransform = engine.world().add<scene::Transform>(playerEntity);
    playerTransform.position.y = 10.1f;
    engine.world().add<scene::Interpolated>(playerEntity);

    auto& player = engine.world().add<Player>(playerEntity);
    player.moveSpeed = player.runSpeed;
    player.local = local;
    player.team = team;

    auto& c = engine.world().add<physics::Collider>(playerEntity);
    c.shape = physics::ShapeType::Capsule;
    c.capsule.radius = 3.f;
    c.capsule.halfHeight = 4.f;
    c.offset.y = 7.f;
    c.layer = L_Player;
    engine.world().add<physics::RigidBody>(playerEntity).type = physics::RigidBody::Type::Kinematic;

    auto& cc = engine.world().add<physics::CharacterController>(playerEntity);
    cc.stepHeight = 1.5f;
    cc.snapDistance = 1.5f;
    cc.skin = 0.05f;
    cc.mask = L_Ground | L_Grate;
    auto& probe = engine.world().add<fx::PaintProbe>(playerEntity);
    probe.offset = {0, 1.0f, 0};
    probe.distance = 2.5f;
    probe.mask = L_Paint;

    auto wallProbe = engine.world().create();
    engine.world().add<scene::Transform>(wallProbe);
    engine.world().add<fx::PaintProbe>(wallProbe).mask = L_Paint;
    player.wallProbe = wallProbe;

    auto archive = static_cast<SarcArchive*>(engine.filesystem().read_file_auto("G:/Pack/Player.pack"));
    const SarcFile& entry = archive->require("Model/Player00.szs").get_archive()->require("Output.bfres");
    const SarcFile& animEntry = archive->require("Model/Player00_anim.szs").get_archive()->require("Output.bfres");

    const BfresModel animModel = animEntry.get_bfres()->parse(entry.get_bfres());
    auto playerModelHandle = engine.models().generate(entry.get_bfres()->models[0].name, animModel.models[0]);

    constexpr float playerModelScale = 1.45f;
    scene::Transform t{};
    t.scale = math::vec3{playerModelScale, playerModelScale, playerModelScale};
    auto playerModel = scene::spawn_model(engine.world(), playerModelHandle, t);

    scene::attach(engine.world(), playerModel, playerEntity);
    player.model = playerModel;
    setup_player_animator(engine, playerModel);
    auto squidHandle = load_pack_model(engine, *archive, "Player_Squid", "Player_Squid_anim");
    auto squid = scene::spawn_model(engine.world(), squidHandle, t);
    scene::attach(engine.world(), squid, playerEntity);
    engine.world().get<ModelRenderer>(squid).visible = false;
    setup_squid_animator(engine, squid);
    player.squid = squid;

    auto hlf = spawn_on_skeleton(engine, load_pack_model(engine, *archive, "Player00_Hlf"), playerModel);
    engine.world().get<ModelRenderer>(hlf).visible = false;
    player.hlf = hlf;

    player.outfit.push_back(
        spawn_on_skeleton(engine, load_model(engine, "G:/Model/Hed_First.szs"), playerModel, {{"root", "head"}}));
    player.outfit.push_back(spawn_on_skeleton(engine, load_model(engine, "G:/Model/Clt_First_F.szs"), playerModel));

    player.outfit.push_back(spawn_on_skeleton(engine, load_model(engine, "G:/Model/Shs_First.szs"), playerModel));
    player.outfit.push_back(spawn_on_skeleton(engine, load_model(engine, "G:/Model/Shs_First.szs", true), playerModel,
                                              {{"leg2sub_L", "leg2sub_R"}, {"foot_L", "foot_R"}, {"toe_L", "toe_R"}},
                                              true));

    auto wpnArchive = static_cast<SarcArchive*>(engine.filesystem().read_file_auto("G:/Pack/Weapon.pack"));

    auto weaponModel = scene::spawn_model(engine.world(), load_pack_model(engine, *wpnArchive, "Wmn_Shot_First"));
    scene::attach(engine.world(), weaponModel, playerModel,
                  scene::find_node(engine.models(), playerModelHandle, "weapon"));
    player.outfit.push_back(weaponModel);

    give_instance_materials(engine, playerModel);
    give_instance_materials(engine, squid);
    for (ecs::Entity part : player.outfit)
        give_instance_materials(engine, part);
    give_instance_materials(engine, hlf);

    give_player_weapon(game_, engine, playerEntity);
    auto& playerWeapon = engine.world().get<Weapon>(player.weapon);
    playerWeapon.model = weaponModel;
    auto& playerInk = engine.world().get<InkEmitter>(playerWeapon.paintEmitter);
    playerInk.color = team;
    playerInk.owner = playerEntity;

    return playerEntity;
}
