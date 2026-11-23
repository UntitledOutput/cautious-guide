#include "states/main_state.hpp"

#include <iostream>
#include <ranges>

#include "core/debug.hpp"
#include "core/hierarchy.hpp"
#include "debug/debug.hpp"
#include "engine.hpp"
#include "fx/particle.hpp"
#include "game/components/player.hpp"
#include "game/game.hpp"
#include "game/weapon_params.hpp"
#include "graphics/camera.hpp"
#include "graphics/primitive.hpp"
#include "loaders/bfres/sarc.hpp"
#include "scene/render_system.hpp"
#include "scene/transform_system.hpp"
#include "states/state_base.hpp"


// base state

void GameState::on_enter(GameCtrl& game, Engine& engine)
{
    // clear world
    engine.regen_world();
}

void GameState::on_update(GameCtrl& game, Engine& engine, float delta) { frameDt = delta; }

// boot state


void BootState::on_enter(GameCtrl& game, Engine& engine)
{
    GameState::on_enter(game, engine);

    var splatGame = dynamic_cast<SplatGame*>(&game);
    splatGame->load_new_state(std::make_unique<MatchScene>());
}

void BootState::on_exit(GameCtrl& game, Engine& engine) {}

void BootState::on_update(GameCtrl& game, Engine& engine, float delta) {}

void BootState::on_fixed_update(GameCtrl& game, Engine& engine, float delta) {}

void BootState::on_render(GameCtrl& game, Engine& engine, float delta) {}

// match scene

#include <SDL.h>
#include <game/components/map.hpp>
#include <game/components/paint.hpp>
#include <imgui.h>
#include <random>
#include "physics/world.hpp"

void give_instance_materials(Engine& engine, ecs::Entity e)
{
    var* mr = engine.world().try_get<ModelRenderer>(e);
    if (!mr)
        return;
    const var& slots = engine.models().get(mr->model).materials;
    mr->overrides.assign(slots.size(), graphics::invalid_material);
    for (size_t i = 0; i < slots.size(); ++i)
        mr->overrides[i] = engine.renderer().clone_material(slots[i]);
}

const SarcFile* get_sarc_file(Engine& engine, std::string path)
{
    // check for if the path starts w/ G:/ and remove it then prepend it for the reader
    var gStart = false;
    if (path.substr(0, 3) == "G:/")
    {
        gStart = true;
        path = path.substr(3);
    }

    var splitPath = util::split(path, ':');
    var main_path = splitPath[0];

    if (gStart)
        main_path = "G:/" + main_path;

    var archive = (SarcArchive*)engine.filesystem().read_file_auto(main_path);

    if (splitPath.size() == 3)
        return &archive->require(splitPath[1]).get_archive()->require(splitPath[2]);
    return &archive->require(splitPath[1]);
}


ecs::Entity spawn_on_skeleton(Engine& engine, graphics::ModelHandle handle, ecs::Entity body,
                              const std::vector<std::pair<std::string, std::string>>& remap = {}, bool mirrorX = false)
{
    var transform = engine.world().get<scene::Transform>(body);
    var& w = engine.world();
    var e = scene::spawn_model(w, handle);
    scene::attach(w, e, body);
    scene::bind_pose_follower(w, engine.models(), e, body, remap, mirrorX);
    return e;
}

// right-hand copy of a one-sided model (shoes): flips x, fixes winding, keeps the bone names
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
    // reflecting x keeps a rotation's x axis and negates the other two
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
    var archive = static_cast<SarcArchive*>(engine.filesystem().read_file_auto(path));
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
    const var& names = entry.get_bfres()->models;
    for (size_t i = 0; i < names.size() && i < data.models.size(); ++i)
        if (names[i].name == modelName)
            return engine.models().generate(modelName, data.models[i]);
    return engine.models().generate(names[0].name, data.models[0]);
}

void switch_weapon(Engine& engine, ecs::Entity playerEntity, const std::string& name)
{
    var& w = engine.world();
    var& player = w.get<Player>(playerEntity);
    var* weapon = w.try_get<Weapon>(player.weapon);
    const WeaponInfo* info = find_weapon(engine, name);
    if (!weapon || !info)
        return;

    var wpnArchive = static_cast<SarcArchive*>(engine.filesystem().read_file_auto("G:/Pack/Weapon.pack"));
    if (wpnArchive && wpnArchive->find("Model/" + info->arcName + ".szs"))
    {
        if (weapon->model != ecs::null_entity)
        {
            std::erase(player.outfit, weapon->model);
            scene::destroy_recursive(w, weapon->model);
        }
        const var bodyHandle = w.get<ModelRenderer>(player.model).model;
        var model = scene::spawn_model(w, load_pack_model_named(engine, *wpnArchive, info->arcName, info->modelName));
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
    var emitter = engine.world().create();
    var& pe = engine.world().add<fx::ParticleEmitter>(emitter, game_.particles->create_emitter(10000));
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
    var& ink = engine.world().add<InkEmitter>(emitter, InkEmitter{.color = 0, .splatSize = 0.5f});
    for (int i = 1; i <= 6; ++i)
        if (int s = game_.paint->stamp_index("Shot01_" + std::to_string(i)); s >= 0)
            ink.stamps.push_back(s);

    var weaponEntity = engine.world().create();
    var& weapon = engine.world().add<Weapon>(weaponEntity);
    weapon.paintEmitter = emitter;

    var& player = engine.world().get<Player>(playerEntity);
    player.weapon = weaponEntity;

    player.jumpSpeed = 125;
    player.gravity = 400;
    apply_weapon_params(engine, weapon, player, "Shot_First_00");
}

ecs::Entity setup_player(SplatGame& game_, Engine& engine)
{
    var playerEntity = engine.world().create();
    var& playerTransform = engine.world().add<scene::Transform>(playerEntity);
    playerTransform.position.y = 10.1f;
    // playerTransform.position.z = -15.f;


    var& player = engine.world().add<Player>(playerEntity);
    player.moveSpeed = player.runSpeed;

    var& c = engine.world().add<physics::Collider>(playerEntity);
    c.shape = physics::ShapeType::Capsule;
    c.capsule.radius = 3.f;
    c.capsule.halfHeight = 4.f;
    c.offset.y = 7.f;
    c.layer = L_Player;
    engine.world().add<physics::RigidBody>(playerEntity).type = physics::RigidBody::Type::Kinematic;

    var& cc = engine.world().add<physics::CharacterController>(playerEntity);
    cc.stepHeight = 1.5f;
    cc.snapDistance = 1.5f;
    cc.skin = 0.05f;
    cc.mask = L_Ground | L_Grate;
    var& probe = engine.world().add<fx::PaintProbe>(playerEntity);
    probe.offset = {0, 1.0f, 0}; // feet are at the entity origin (capsule offset 7 - halfHeight 4 - radius 3)
    probe.distance = 2.5f;
    probe.mask = L_Paint;

    var wallProbe = engine.world().create();
    engine.world().add<scene::Transform>(wallProbe);
    engine.world().add<fx::PaintProbe>(wallProbe).mask = L_Paint;
    player.wallProbe = wallProbe;

    engine.filesystem().set_local_path(
        "D:\\Programs\\cemu_1.26.2\\cemu_1.26.2\\mlc01\\usr\\title\\00050000\\10176900\\content\\");
    engine.filesystem().add_overlay_path(
        "D:/Programs/cemu_1.26.2/cemu_1.26.2/mlc01/usr/title/0005000e/10176900/content/");

    var archive = static_cast<SarcArchive*>(engine.filesystem().read_file_auto("G:/Pack/Player.pack"));
    const SarcFile& entry = archive->require("Model/Player00.szs").get_archive()->require("Output.bfres");
    const SarcFile& animEntry = archive->require("Model/Player00_anim.szs").get_archive()->require("Output.bfres");

    const BfresModel animModel = animEntry.get_bfres()->parse(entry.get_bfres());
    var playerModelHandle = engine.models().generate(entry.get_bfres()->models[0].name, animModel.models[0]);

    constexpr float playerModelScale = 1.45f;
    scene::Transform t{};
    t.scale = math::vec3{playerModelScale, playerModelScale, playerModelScale};
    var playerModel = scene::spawn_model(engine.world(), playerModelHandle, t);

    scene::attach(engine.world(), playerModel, playerEntity);
    player.model = playerModel;
    setup_player_animator(engine, playerModel);
    var squidHandle = load_pack_model(engine, *archive, "Player_Squid", "Player_Squid_anim");
    var squid = scene::spawn_model(engine.world(), squidHandle, t);
    scene::attach(engine.world(), squid, playerEntity); // facing is on the player entity, same as the body
    engine.world().get<ModelRenderer>(squid).visible = false;
    setup_squid_animator(engine, squid);
    player.squid = squid;


    var hlf = spawn_on_skeleton(engine, load_pack_model(engine, *archive, "Player00_Hlf"), playerModel);
    engine.world().get<ModelRenderer>(hlf).visible = false;
    player.hlf = hlf;

    player.outfit.push_back(
        spawn_on_skeleton(engine, load_model(engine, "G:/Model/Hed_First.szs"), playerModel, {{"root", "head"}}));
    player.outfit.push_back(spawn_on_skeleton(engine, load_model(engine, "G:/Model/Clt_First_F.szs"), playerModel));

    // shoes are a single left foot; the right one is a mirrored copy riding the _R bones
    player.outfit.push_back(spawn_on_skeleton(engine, load_model(engine, "G:/Model/Shs_First.szs"), playerModel));
    player.outfit.push_back(spawn_on_skeleton(engine, load_model(engine, "G:/Model/Shs_First.szs", true), playerModel,
                                              {{"leg2sub_L", "leg2sub_R"}, {"foot_L", "foot_R"}, {"toe_L", "toe_R"}},
                                              true));

    var wpnArchive = static_cast<SarcArchive*>(engine.filesystem().read_file_auto("G:/Pack/Weapon.pack"));

    var weaponModel = scene::spawn_model(engine.world(), load_pack_model(engine, *wpnArchive, "Wmn_Shot_First"));
    scene::attach(engine.world(), weaponModel, playerModel,
                  scene::find_node(engine.models(), playerModelHandle, "weapon"));
    player.outfit.push_back(weaponModel);

    give_instance_materials(engine, playerModel);
    give_instance_materials(engine, squid);
    for (ecs::Entity part : player.outfit)
        give_instance_materials(engine, part);
    give_instance_materials(engine, hlf);

    give_player_weapon(game_, engine, playerEntity);
    engine.world().get<Weapon>(player.weapon).model = weaponModel;


    return playerEntity;
}

void MatchScene::on_enter(GameCtrl& game, Engine& engine)
{
    GameState::on_enter(game, engine);

    engine.physics().events().clear();
    engine.input().set_mouse_captured(true);

    var& game_ = dynamic_cast<SplatGame&>(game);

    const TeamColors tc = load_team_colors(engine, "Vss_Regular_PinkBlue");
    game_.paint->paintColors[0] = tc.a;
    game_.paint->paintColors[1] = tc.b;
    game_.paint->paintColors[3] = tc.neutral;

    var cam = engine.world().create();
    engine.world().add<graphics::Camera>(cam);
    engine.world().add<scene::Transform>(cam);
    var& playerCamera = engine.world().add<PlayerCamera>(cam);
    var& gc = engine.world().get<graphics::Camera>(cam);
    gc.fov = 55.f;
    gc.z_near = 2.f;
    gc.z_far = 20000.f;

    var plr = setup_player(game_, engine);

    engine.world().get<PlayerCamera>(cam).player = plr;

    // add test area for paint testing
    var map = engine.world().create();
    var mapScene = setup_map(engine, map, *game_.paint, "Fld_Crank00_Vss");

    engine.world().get<scene::Transform>(plr).position = mapScene.objects_named("RespawnPos")[0]->position;
}

void MatchScene::on_exit(GameCtrl& game, Engine& engine) {}

void free_cam(Engine& engine, float dt)
{
    engine.world().view<scene::Transform, FreeCam>().each(
        [&](ecs::Entity e, scene::Transform& wt, FreeCam& _cam)
        {
            var& in = engine.input();

            // hold right mouse to look, so the cursor is free otherwise
            bool wantLook = in.mouse_down(SDL_BUTTON_RIGHT);
            if (wantLook != _cam.looking)
            {
                in.set_mouse_captured(wantLook);
                _cam.looking = wantLook;
            }

            // load from quaternion
            var euler = math::to_euler(wt.rotation);

            if (_cam.looking)
            {
                euler.y -= in.mouse_delta().x * _cam.sensitivity;
                euler.x -= in.mouse_delta().y * _cam.sensitivity;
                euler.x = std::clamp(euler.x, -1.55f, 1.55f);
            }
            wt.rotation = math::from_euler(euler);

            var rot = wt.rotation;
            var forward = math::rotate(rot, math::vec3{0.0f, 0.0f, -1.0f});
            var right = math::rotate(rot, math::vec3{1.0f, 0.0f, 0.0f});

            var move = math::vec3{};

            var moveAxis = engine.actions().axis2(engine.actions().find("move"));

            move += forward * moveAxis.y;
            move += right * moveAxis.x;

            if (in.key_down(SDL_SCANCODE_E))
                move.y += 1.0f;
            if (in.key_down(SDL_SCANCODE_Q))
                move.y -= 1.0f;


            if (dot(move, move) > 0.0f)
            {
                float s = _cam.speed * (in.key_down(SDL_SCANCODE_LSHIFT) ? 4.0f : 1.0f);
                wt.position += normalize(move) * s * dt;
            }
        });
}

void MatchScene::on_update(GameCtrl& game, Engine& engine, float delta)
{
    GameState::on_update(game, engine, delta);
    if (engine.input().key_press(SDL_SCANCODE_ESCAPE))
        engine.input().toggle_mouse_captured();

    if (engine.input().key_press(SDL_SCANCODE_F1))
    {
        var& w = engine.world();
        var cam = w.view<graphics::Camera>().first();
        if (cam != ecs::null_entity)
        {
            if (w.contains<FreeCam>(cam))
            {
                w.remove<FreeCam>(cam);
                engine.input().set_mouse_captured(true); // back to the player camera's capture
            }
            else
                w.add<FreeCam>(cam);
        }
    }


    free_cam(engine, delta);
    update_player(engine, dynamic_cast<SplatGame&>(game), delta);
    scene::run_animators(engine.world(), engine.models(), delta);
    apply_player_aim(engine, delta);
    apply_player_hair(engine, delta);
    scene::follow_poses(engine.world(), engine.models());
    update_player_weapons(engine, dynamic_cast<SplatGame&>(game), delta);
    graphics::update_camera(engine);
}

void MatchScene::on_fixed_update(GameCtrl& game, Engine& engine, float delta)
{
    update_player_movement(engine, delta);
    dynamic_cast<SplatGame&>(game).particles->simulate(engine.world(), engine.physics(), delta);
}

void MatchScene::on_render(GameCtrl& game, Engine& engine, float delta)
{
    scene::update_world_transforms(engine.world(), engine.models());
    capture_env_probes(engine);

    var& game_ = dynamic_cast<SplatGame&>(game);
    var focusEntity = engine.world().view<Player>().first();
    update_player_materials(engine, game_);
    var& w = engine.world();
    const var camEntity = w.view<PlayerCamera>().first();
    const var* pc = w.try_get<PlayerCamera>(camEntity);
    const var* focusT = pc ? w.try_get<scene::Transform>(pc->player) : nullptr;
    const math::vec3 focusPos = focusT ? focusT->position : math::vec3{};
    update_scene_fx(engine, focusPos);
    update_sun_shadows(engine, focusPos);

    scene::render_models(engine.world(), engine.models(), engine.renderer());

    var& particles = *dynamic_cast<SplatGame&>(game).particles;
    particles.flush(engine.world(), frameDt);
    game_.paint->flush(engine.world(), engine.physics());
    debug::updateDebugMenu(engine, frameDt);

    ImGui::Begin("value tweaking");

    const int texCount = int(engine.renderer().texture_count());
    ImGui::SliderInt("texture index", &debugImage, 0, std::max(0, texCount - 1));
    if (const u32 tex = engine.renderer().native_texture(u32(debugImage)))
        ImGui::Image(ImTextureRef(ImTextureID(tex)), ImVec2(100, 100));


    if (var* player = w.try_get<Player>(pc ? pc->player : ecs::null_entity))
    {
        ImGui::DragFloat("run speed", &player->runSpeed);
        ImGui::DragFloat("jump", &player->jumpSpeed);
        ImGui::DragFloat("grav", &player->gravity);
    }

    if (camEntity != ecs::null_entity && ImGui::CollapsingHeader("player camera"))
    {
        var& pc = engine.world().get<PlayerCamera>(camEntity);
        var& gc = engine.world().get<graphics::Camera>(camEntity);
        ImGui::DragFloat("pivot height", &pc.pivotHeight, 0.1f);
        ImGui::DragFloat("pitch up", &pc.pitchUp, 0.5f, -89.f, 0.f);
        ImGui::DragFloat("pitch down", &pc.pitchDown, 0.5f, 0.f, 89.f);
        ImGui::DragFloat("look ahead", &pc.lookAhead, 0.1f);
        ImGui::DragFloat("distance scale", &pc.distanceScale, 0.01f);
        ImGui::DragFloat("fov", &gc.fov, 0.1f, 20.f, 110.f);
        ImGui::SliderFloat("yValue", &pc.yValue, 0.f, 1.f);
        ImGui::DragFloat("sensitivity", &pc.sensitivity, 0.01f);
        ImGui::DragFloat("mouse scale", &pc.mouseScale);
    }

    if (ImGui::CollapsingHeader("chara lighting"))
    {
        var& r = engine.renderer();
        graphics::SceneLighting sl = r.scene_lighting();
        bool changed = false;

        changed |= ImGui::DragFloat3("sun color", &sl.sunColor.x, 0.01f);
        ImGui::TextDisabled("target 3.52 3.52 2.80");
        changed |= ImGui::DragFloat3("sun dir", &sl.sunDirection.x, 0.01f);
        ImGui::TextDisabled("target 0.37 0.71 -0.60 (or negated)");

        changed |= ImGui::DragFloat3("chara sky", &sl.charaSkyColor.x, 0.005f);
        ImGui::TextDisabled("target 0.315 0.366 0.231");
        changed |= ImGui::DragFloat3("chara ground", &sl.charaGroundColor.x, 0.005f);
        ImGui::TextDisabled("target 0.270 0.164 0.053");
        changed |= ImGui::DragFloat3("chara hemi dir", &sl.charaHemiDir.x, 0.01f);
        ImGui::TextDisabled("target 0.01 0.89 -0.45");

        changed |= ImGui::DragFloat("ambient scale (postParams.z)", &sl.postParams.z, 0.01f);
        ImGui::TextDisabled("target 1.0");

        changed |= ImGui::DragFloat("sun intensity", &sl.sunColor.w);

        if (changed)
            r.set_scene_lighting(sl);
    }

    if (ImGui::CollapsingHeader("exposure"))
    {
        var& ps = engine.renderer().post_settings();
        ImGui::Checkbox("auto", &ps.autoExposure);
        ImGui::DragFloat("fixed exposure", &ps.exposure, 0.01f, 0.05f, 8.0f);
        ImGui::DragFloat("strength", &ps.exposureStrength, 0.01f, 0.0f, 1.0f);
        ImGui::DragFloat("min", &ps.exposureMin, 0.01f, 0.05f, 8.0f);
        ImGui::DragFloat("max", &ps.exposureMax, 0.01f, 0.05f, 8.0f);
        ImGui::DragFloat("speed", &ps.exposureSpeed, 0.05f, 0.0f, 10.0f);
    }

    if (ImGui::CollapsingHeader("team colors"))
    {
        static const char* sets[] = {"Vss_Regular_OrangeBlue_Default",
                                     "Vss_Regular_PinkOrange",
                                     "Vss_Regular_PinkBlue",
                                     "Vss_Regular_PinkGreen",
                                     "Vss_Regular_BlueLime",
                                     "Vss_Regular_GreenPurple",
                                     "Vss_Regular_LightBlueDarkBlue",
                                     "Vss_Regular_LightBlueYellow",
                                     "Vss_Regular_TurquoiseOrange",
                                     "Vss_Gachi_YellowLilac_Default",
                                     "Vss_Gachi_DarkblueYellow",
                                     "Vss_Gachi_GreenMazenta",
                                     "Vss_Gachi_GreenOrange",
                                     "Vss_Gachi_LightgreenBlue",
                                     "Vss_Gachi_LumigreenPurple",
                                     "Vss_Gachi_SodaPink",
                                     "Vss_Option_BlueOrange",
                                     "Msn_Green_Default",
                                     "Msn_DarkBlue",
                                     "Msn_Lilac",
                                     "Msn_LumiGreen",
                                     "Msn_Marigold",
                                     "Msn_MothGreen",
                                     "Msn_NightLumiGreen",
                                     "Msn_NightMarigold",
                                     "Msn_Option_Yellow",
                                     "Msn_Orange",
                                     "Msn_Soda",
                                     "Msn_Turquoise",
                                     "Msn_Yellow",
                                     "Tut_Enemy"};
        static int current = 0;
        if (ImGui::Combo("set", &current, sets, IM_ARRAYSIZE(sets)))
        {
            const TeamColors tc = load_team_colors(engine, sets[current]);
            game_.paint->paintColors[0] = tc.a;
            game_.paint->paintColors[1] = tc.b;
            game_.paint->paintColors[3] = tc.neutral;
        }
    }

    if (ImGui::CollapsingHeader("ink stain"))
    {
        engine.world().view<Player>().each(
            [&](ecs::Entity, Player& p)
            {
                if (ImGui::Button("splat"))
                    p.stainAmount = 1.0f;
                ImGui::SliderFloat("amount", &p.stainAmount, 0.0f, 1.0f);
                ImGui::DragFloat("fade time", &p.stainFadeTime, 0.05f, 0.0f, 20.0f);
            });
    }

    if (ImGui::CollapsingHeader("weapon"))
    {
        engine.world().view<Weapon>().each(
            [&](ecs::Entity, Weapon& w)
            {
                ImGui::PushID(&w);
                ImGui::DragFloat("particle speed", &w.particleSpeed, 1.0f, 0.0f, 5000.0f);
                ImGui::DragFloat("particle size", &w.particleSize, 0.01f, 0.01f, 20.0f);
                ImGui::DragFloat("paint size", &w.inkPaintSize, 0.01f, 0.01f, 50.0f);
                ImGui::DragFloat("shoot cooldown", &w.shootCooldown, 0.001f, 0.0f, 2.0f);
                ImGui::DragInt("shots per burst", &w.shootCount, 0.1f, 1, 32);
                ImGui::DragFloat("aim range", &w.aimRange, 1.0f, 0.0f, 2000.0f);
                ImGui::DragFloat("drag", &w.particleDrag, 0.01f, 0.0f, 20.0f);
                ImGui::DragFloat("gravity", &w.particleGravity, 0.1f, -2000.0f, 0.0f);
                ImGui::Separator();
                ImGui::PopID();
            });
    }

    if (ImGui::CollapsingHeader("hair physics"))
    {
        engine.world().view<Player>().each(
            [&](ecs::Entity, Player& p)
            {
                ImGui::Checkbox("enabled", &p.hair.enabled);
                ImGui::DragFloat("stiffness", &p.hair.stiffness, 0.1f, 0.0f, 100.0f);
                ImGui::DragFloat("damping", &p.hair.damping, 0.005f, 0.0f, 1.0f);
                ImGui::DragFloat("gravity", &p.hair.gravity, 1.0f, 0.0f, 1000.0f);
            });
    }

    if (ImGui::CollapsingHeader("weapon config"))
    {
        engine.world().view<Player>().each(
            [&](ecs::Entity e, Player& p)
            {
                var* w = engine.world().try_get<Weapon>(p.weapon);
                if (!w)
                    return;
                ImGui::PushID(&p);
                if (ImGui::BeginCombo("weapon selector", w->infoName.c_str()))
                {
                    for (const WeaponInfo& info : weapon_list(engine))
                        if (ImGui::Selectable((info.name + " (" + info.type + ")").c_str(), info.name == w->infoName))
                        {
                            switch_weapon(engine, e, info.name);
                        }
                    ImGui::EndCombo();
                }
                ImGui::Text("%s held=%d speed=%.1f", w->type.c_str(), int(p.shooting), p.moveSpeed);
                ImGui::DragFloat("run speed", &p.runSpeed, 0.1f, 1.0f, 500.0f);

                bool changed = false;
                WeaponUnitScale& s = gWeaponScale;
                if (ImGui::TreeNode("units"))
                {
                    changed |= ImGui::DragFloat("speed scale", &s.speed, 0.5f, 1.0f, 500.0f);
                    changed |= ImGui::DragFloat("distance scale", &s.distance, 0.01f, 0.01f, 20.0f);
                    changed |= ImGui::DragFloat("particle size (Jr. ref)", &s.particleSize, 0.01f, 0.01f, 20.0f);
                    changed |= ImGui::DragFloat("paint size (Jr. ref)", &s.paintSize, 0.01f, 0.01f, 50.0f);
                    changed |= ImGui::DragFloat("ink gravity", &s.gravity, 10.0f, -20000.0f, 0.0f);
                    changed |= ImGui::DragFloat("paint ray depth", &s.paintRayDepth, 0.5f, 1.0f, 500.0f);
                    ImGui::TreePop();
                }
                if (ImGui::TreeNode("shooting"))
                {
                    changed |= ImGui::DragFloat("fire rate", &s.fireRate, 0.01f, 0.05f, 10.0f);
                    changed |= ImGui::DragFloat("spread", &s.spread, 0.01f, 0.0f, 5.0f);
                    changed |= ImGui::DragFloat("straight time", &s.straightTime, 0.01f, 0.0f, 10.0f);
                    changed |= ImGui::DragFloat("lifetime", &s.lifetime, 0.01f, 0.05f, 10.0f);
                    changed |= ImGui::DragFloat("firing move speed", &s.fireMoveSpeed, 0.01f, 0.0f, 5.0f);
                    ImGui::DragFloat("muzzle offset", &s.muzzleOffset, 0.1f, 0.0f, 50.0f);
                    ImGui::TreePop();
                }
                if (ImGui::TreeNode("charger"))
                {
                    changed |= ImGui::DragFloat("charge time", &s.chargeTime, 0.01f, 0.05f, 10.0f);
                    changed |= ImGui::DragFloat("charge range", &s.chargeRange, 0.01f, 0.05f, 10.0f);
                    changed |= ImGui::DragFloat("charging move scale", &s.chargeMoveScale, 0.01f, 0.0f, 5.0f);
                    changed |= ImGui::DragFloat("trail size", &s.chargeTrailSize, 0.01f, 0.01f, 5.0f);
                    changed |= ImGui::DragFloat("trail spacing", &s.chargeTrailSpacing, 0.1f, 1.0f, 200.0f);
                    ImGui::TreePop();
                }
                if (ImGui::TreeNode("roller"))
                {
                    changed |= ImGui::DragFloat("width", &s.rollerWidth, 0.01f, 0.05f, 10.0f);
                    changed |= ImGui::DragFloat("stamp size", &s.rollerStampSize, 0.01f, 0.01f, 10.0f);
                    changed |= ImGui::DragInt("lanes", &s.rollerLanes, 0.1f, 1, 16);
                    ImGui::DragFloat("paint rate", &s.rollerRate, 0.5f, 1.0f, 240.0f);
                    ImGui::DragFloat("forward offset", &s.rollerForward, 0.1f, -50.0f, 50.0f);
                    ImGui::DragFloat("height offset", &s.rollerHeight, 0.1f, 0.0f, 50.0f);
                    changed |= ImGui::DragFloat("flick count", &s.splashCount, 0.01f, 0.05f, 10.0f);
                    changed |= ImGui::DragFloat("flick speed", &s.splashSpeed, 0.01f, 0.05f, 10.0f);
                    changed |= ImGui::DragFloat("flick spread", &s.splashSpread, 0.01f, 0.0f, 5.0f);
                    changed |= ImGui::DragFloat("flick cooldown", &s.flickCooldown, 0.01f, 0.05f, 10.0f);
                    ImGui::TreePop();
                }
                if (ImGui::Button("reset scales"))
                {
                    gWeaponScale = {};
                    changed = true;
                }
                if (changed)
                    apply_weapon_params(engine, *w, p, w->infoName);
                ImGui::PopID();
                ImGui::Separator();
            });
    }

    ImGui::End();
}
