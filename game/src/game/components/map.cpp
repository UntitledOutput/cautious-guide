#include "game/components/map.hpp"

#include "core/ecs.hpp"
#include "core/components/transform.hpp"
#include "graphics/model.hpp"
#include "scene/render_system.hpp"
#include "core/components/hierarchy.hpp"
#include <core/hierarchy.hpp>

#include "game/game.hpp"
#include "loaders/bfres/sarc.hpp"
#include "game/map_scene.hpp"
#include <cctype>
#include <filesystem>
#include <unordered_map>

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

    const SarcArchive* find_model_archive(Engine& engine, const std::string& name)
    {
        const std::string loose = "G:/Model/" + name + ".szs";
        if (std::filesystem::exists(engine.filesystem().resolve_path(loose)))
            return static_cast<SarcArchive*>(engine.filesystem().read_file_auto(loose));
        for (const char* path : {"G:/Pack/Obj.pack", "G:/Pack/ObjSmall.pack", "G:/Pack/Enemy.pack"})
        {
            var pack = static_cast<SarcArchive*>(engine.filesystem().read_file_auto(path));
            if (const SarcFile* f = pack->find("Model/" + name + ".szs"))
                return f->get_archive();
        }
        return nullptr;
    }

    ObjectAsset load_object_asset(Engine& engine, const MapObject& o)
    {
        for (const auto& name : model_candidates(o))
        {
            const SarcArchive* archive = find_model_archive(engine, name);
            if (!archive)
                continue;
            const SarcFile* entry = archive->find("Output.bfres");
            if (!entry)
                continue;

            var bfres = entry->get_bfres();
            BfresModel data = bfres->parse();
            if (data.models.empty())
                continue;

            size_t pick = 0;
            for (size_t i = 0; i < bfres->models.size(); ++i)
                if (bfres->models[i].name == o.unitName)
                {
                    pick = i;
                    break;
                }

            ObjectAsset asset;
            asset.model = engine.models().generate(o.unitName, data.models[pick]);
            if (const SarcFile* k = archive->find(o.unitName + ".kcl"))
                asset.kcl = k->get_kcl();
            else if (const SarcFile* k2 = archive->find(name + ".kcl"))
                asset.kcl = k2->get_kcl();
            return asset;
        }
        return {};
    }

    void add_object_collision(Engine& engine, const KclFile& kcl, const math::mat4& m)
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
        var collider = engine.world().create();
        engine.world().add<scene::Transform>(collider);
        var& kc = engine.world().add<physics::Collider>(collider);
        kc.shape = physics::ShapeType::Mesh;
        kc.mesh.id = engine.physics().meshes().add(std::move(verts), std::move(idx), std::move(attrs));
        kc.layer = L_Ground;
    }

    void spawn_map_objects(Engine& engine, const MapScene& mapScene, std::initializer_list<std::string_view> layers)
    {
        std::unordered_map<std::string, ObjectAsset> cache;
        for (const MapObject* o : mapScene.objects_in(layers))
        {
            if (o->unitName.starts_with("Fld_"))
                continue;

            var it = cache.find(o->unitName);
            if (it == cache.end())
            {
                ObjectAsset asset;
                try
                {
                    asset = load_object_asset(engine, *o);
                }
                catch (const std::exception& e)
                {
                    std::cout << "map: " << o->unitName << " failed: " << e.what() << "\n";
                }
                if (asset.model == graphics::invalid_model)
                    std::cout << "map: no model for " << o->unitName << "\n";
                it = cache.emplace(o->unitName, asset).first;
            }
            if (it->second.model == graphics::invalid_model)
                continue;

            scene::Transform t;
            t.position = o->position;
            t.rotation = math::from_euler(
                {math::radians(o->rotationDeg.x), math::radians(o->rotationDeg.y), math::radians(o->rotationDeg.z)});
            t.scale = o->scale;
            scene::spawn_model(engine.world(), it->second.model, t);
            if (it->second.kcl)
                add_object_collision(engine, *it->second.kcl, t.matrix());
        }
    }

} // namespace

graphics::TextureHandle load_env_texture(Engine& engine, const std::string& name)
{
    var pack = static_cast<SarcArchive*>(engine.filesystem().read_file_auto("G:/Pack/Env.pack"));
    const SarcFile* cmn = pack->find("Env/Cmn.szs");
    if (!cmn)
        return graphics::invalid_handle;
    const SarcFile* genvb = cmn->get_archive()->find("Gambit.genvb");
    if (!genvb)
        return graphics::invalid_handle;
    const SarcFile* res = genvb->get_archive()->find("collect.genvres");
    if (!res)
        return graphics::invalid_handle;

    const BfresModel data = res->get_bfres()->parse();
    for (const auto& t : data.textures)
    {
        if (t.name != name || t.mips.empty())
            continue;
        const u32 fmt = t.format == graphics::TextureFormat::R8 ? 0x1903u
            : t.format == graphics::TextureFormat::RG8          ? 0x8227u
            : t.format == graphics::TextureFormat::RGB8         ? 0x1907u
                                                                : 0x1908u;
        return engine.renderer().create_texture({int(t.width), int(t.height), t.mips[0], fmt, false});
    }
    return graphics::invalid_handle;
}

void update_scene_fx(Engine& engine, math::vec3 focus)
{
    var& r = engine.renderer();
    engine.world().view<SceneFx>().each(
        [&](ecs::Entity, SceneFx& fx)
        {
            const double now =
                std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
            if (fx.startTime < 0.0)
                fx.startTime = now;
            const float seconds = float(now - fx.startTime);

            graphics::SceneLighting l = r.scene_lighting();
            l.cloudScroll.x = std::fmod(fx.cloudVelocity.x * seconds, 1.0f);
            l.cloudScroll.y = std::fmod(fx.cloudVelocity.y * seconds, 1.0f);
            l.blobShadow = {focus.x, focus.y, focus.z, l.blobShadow.w};
            r.set_scene_lighting(l);
        });
}

void update_sun_shadows(Engine& engine, math::vec3 focus)
{
    constexpr u32 depth32f = 0x8CAC;
    var& r = engine.renderer();
    engine.world().view<SunShadow>().each(
        [&](ecs::Entity, SunShadow& s)
        {
            if (s.target == graphics::invalid_handle)
            {
                s.target = r.create_render_target({s.size, s.size, {}, depth32f});
                r.set_global_texture("shadowMap", r.render_target_depth(s.target));
            }

            graphics::SceneLighting light = r.scene_lighting();
            const math::vec3 toSun =
                math::normalize(math::vec3{light.sunDirection.x, light.sunDirection.y, light.sunDirection.z});
            const math::vec3 up = std::abs(toSun.y) > 0.99f ? math::vec3{0, 0, 1} : math::vec3{0, 1, 0};

            const math::mat4 view = math::look_at(toSun, math::vec3{0, 0, 0}, up);
            const math::vec3 lp = math::transform_point(view, focus);
            const float texel = 2.0f * s.extent / float(s.size);
            const float cx = std::round(lp.x / texel) * texel;
            const float cy = std::round(lp.y / texel) * texel;
            const float half = s.depthRange * 0.5f;

            graphics::CameraData cam{};
            cam.view = view;
            cam.projection =
                math::ortho(cx - s.extent, cx + s.extent, cy - s.extent, cy + s.extent, -lp.z - half, -lp.z + half);
            cam.viewProjection = cam.projection * cam.view;
            const math::vec3 eye = focus + toSun * half;
            cam.position = {eye.x, eye.y, eye.z, 1.0f};

            r.render_shadow_map(s.target, cam, [&] { scene::render_models(engine.world(), engine.models(), r); });

            light.shadowViewProj = cam.viewProjection;
            light.shadowParams = {1.0f, s.bias, 1.0f / float(s.size), s.strength};
            r.set_scene_lighting(light);
        });
}

void capture_env_probes(Engine& engine)
{
    var& r = engine.renderer();
    engine.world().view<EnvProbe>().each(
        [&](ecs::Entity, EnvProbe& p)
        {
            if (p.captured)
                return;
            r.capture_cubemap(p.cube, p.position, p.zNear, p.zFar,
                              [&] { scene::render_models(engine.world(), engine.models(), r); });
            r.set_global_texture(p.sampler, p.cube);
            p.captured = true;
        });
}

MapScene setup_map(Engine& engine, ecs::Entity map, fx::PaintMgr& paint, const std::string& mapFile)
{
    MapScene mapScene = load_map_scene(engine, mapFile);
    const std::string mapId =
        mapScene.fieldName.starts_with("Fld_") ? mapScene.fieldName.substr(4) : mapScene.fieldName;
    var archive = static_cast<SarcArchive*>(engine.filesystem().read_file_auto("G:/Model/Fld_" + mapId + ".szs"));

    const SarcFile* entry = &archive->require("Output.bfres");
    const KclFile* kcl = archive->require("Fld_" + mapId + ".kcl").get_kcl();

    BfresModel mapData = entry->get_bfres()->parse();
    exclude_grates_from_paint(mapData.models[0], *kcl);

    scene::Transform gt;
    //gt.scale *= 0.8f;
    //gt.rotation = math::from_euler(math::vec3{0, math::radians(180),0});

    ecs::Entity mainMapModel = ecs::null_entity;
    graphics::ModelHandle mainMapModelHandle = graphics::invalid_model;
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

        bool bakedSun = false;
        for (const auto& mat : mapData.models[i].materials)
        {
            const auto it = mat.params.find("bake_shadow_type");
            if (it != mat.params.end())
                if (const int* v = std::get_if<int>(&it->second); v && (*v == 1 || *v == 2))
                    bakedSun = true;
        }
        engine.world().get<ModelRenderer>(model).castShadow = !bakedSun;

        // set main model
        if (bfres->models[i].name == "Fld_"+mapId)
        {
            mainMapModel = model;
            mainMapModelHandle = mapModelHandle;
        } else
        {
            
        }

        if (mapData.models[i].animations.size() > 0)
        {

            engine.world().add<Pose>(model);
            var& animator = engine.world().add<Animator>(model);
            for (const auto& skeletal_anim : bfres->skeletalAnims)
            {
                if (skeletal_anim.name == bfres->models[i].name + "_auto")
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
    if (mainMapModel == ecs::null_entity)
        throw_error("map: no Fld_" + mapId + " model in the field archive");

    spawn_map_objects(engine, mapScene, {"Cmn", "Pnt", "Day"});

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

        const TeamColors teams = load_team_colors(engine);
    paint.paintColors[0] = teams.a;
    paint.paintColors[1] = teams.b;
    paint.paintColors[3] = teams.neutral;

        paint.paintColors[0] = {0.851f, 0.302f, 0.0005f, 1.0f};

    var& r = engine.renderer();
    for (var mat : asset.materials)
    {
        r.set_material_param(mat, "usePaintMap", 1);
        r.set_material_texture(mat, "paintMap", paintable.displayTexture);
        for (int i = 0; i < 4; ++i)
            r.set_material_param(mat, "paintColor" + std::to_string(i), paint.paintColors[i]);
    }

    const MapLighting light = mapScene.lighting();
    const auto linear = [](math::vec4 c, float k)
    { return math::vec4{std::pow(c.x, 2.2f) * k, std::pow(c.y, 2.2f) * k, std::pow(c.z, 2.2f) * k, 0.0f}; };
    const auto raw = [](math::vec4 c, float k) { return math::vec4{c.x * k, c.y * k, c.z * k, 0.0f}; };

    graphics::SceneLighting sl;
    sl.sunDirection = {-light.sunDirection.x, -light.sunDirection.y, -light.sunDirection.z, 0.0f};
    sl.sunColor = raw(light.sunColor, light.sunIntensity);
    sl.skyColor = linear(light.skyColor, light.hemisphereIntensity);
    sl.groundColor = linear(light.groundColor, light.hemisphereIntensity);
    sl.fogColor = linear(light.fogColor, 1.0f);
    sl.fogColor.w = light.fogColor.w;
    sl.fogParams = {light.fogStart, light.fogEnd, 0.0f, 0.0f};
    sl.fog2Color = linear(light.fog2Color, 1.0f);
    sl.fog2Color.w = light.fog2Color.w;
    sl.fog2Params = {light.fog2Start, light.fog2End, 0.0f, 0.0f};

    const graphics::TextureHandle cloudTex =
        light.cloudEnabled ? load_env_texture(engine, "gambit_cloud") : graphics::invalid_handle;
    if (cloudTex != graphics::invalid_handle)
        r.set_global_texture("cloudMap", cloudTex);
    sl.cloudParams = {1.0f / light.cloudSize, light.cloudDensity, cloudTex != graphics::invalid_handle ? 1.0f : 0.0f,
                      0.0f};
    sl.cloudScroll = {0.0f, 0.0f, light.cloudScale.x, light.cloudScale.y};

    sl.blobShadow = {0.0f, 0.0f, 0.0f, 6.0f};
    sl.blobParams = {light.sealAlphaMax, 12.0f, 1.0f, 0.0f};

    sl.ccParams = {light.ccSaturation, light.ccBrightness, light.ccGamma, light.ccEnabled ? 1.0f : 0.0f};
    sl.ccTint = {light.ccTint.x, light.ccTint.y, light.ccTint.z, light.ccContrast};

    if (light.hasCharaHemisphere)
    {
        sl.charaSkyColor = raw(light.charaSkyColor, light.charaHemisphereIntensity * 0.675f);
        sl.charaGroundColor = raw(light.charaGroundColor, light.charaHemisphereIntensity * 0.675f);
    }
    else
    {
        sl.charaSkyColor = sl.skyColor;
        sl.charaGroundColor = sl.groundColor;
    }
    const math::vec3 cd = math::normalize(light.charaHemisphereDir);
    sl.charaHemiDir = {cd.x, cd.y, cd.z, light.specularShadowEffect};

    if (light.ccHasCurves)
    {
        const std::vector<byte> lut = light.cc_lut();
        const graphics::TextureHandle curveTex = r.create_texture({256, 1, lut, 0x1908u, false, false});
        r.set_global_texture("ccCurve", curveTex);
    }
    sl.postParams = {0.0f, light.ccHasCurves ? 1.0f : 0.0f, 1.3f, 0.2f};

    r.set_scene_lighting(sl);

    for (size_t i = 0; i < 5; ++i)
    {
        if (i < light.inkIlluminants.size())
        {
            const auto& il = light.inkIlluminants[i];
            sl.inkHighlightDir[i] = {il.toLight.x, il.toLight.y, il.toLight.z, il.intensity};
            sl.inkHighlightColor[i] = {il.color.x, il.color.y, il.color.z, il.radius};
        }
        else
            sl.inkHighlightDir[i] = {0.0f, 0.0f, 0.0f, 0.0f};
    }

    var& post = r.post_settings();
    post.enabled = true;
    post.bloom = light.bloomEnabled;
    post.bloomIntensity = light.bloomIntensity;
    post.bloomIterations = light.bloomIterations;
    post.bloomThreshold = 0.75f;
    post.dof = light.dofEnabled;
    post.dofStart = light.dofStart;
    post.dofEnd = light.dofEnd;
    post.dofLevel = light.dofLevel;

const std::string sky = mapScene.env.skyModels.empty() ? "VR_SkyDaytime00" : mapScene.env.skyModels.front();
    var skyArchive = static_cast<SarcArchive*>(engine.filesystem().read_file_auto("G:/Model/" + sky + ".szs"));
    var skyBfres = skyArchive->find("Output.bfres")->get_bfres();

    graphics::ModelData skyData = skyBfres->parse().models[0];
    for (auto& node : skyData.nodes)
        std::erase_if(node.meshes,
                      [&](u32 mi) { return skyData.materials[skyData.meshes[mi].material].name.starts_with("VRC_"); });

    scene::Transform skyT;
    skyT.rotation = math::from_euler({0.0f, math::radians(mapScene.info["RotateVR"].as_float()), 0.0f});
    skyT.position.y = mapScene.info["YoffsetVR"].as_float();
    var skyModelHandle = engine.models().generate(skyBfres->models[0].name, skyData);
    scene::spawn_model(engine.world(), skyModelHandle, skyT);

    for (const MapCubemap& c : mapScene.cubemaps())
    {
        var probe = engine.world().create();
        var& p = engine.world().add<EnvProbe>(probe);
        p.cube = r.create_cubemap(256);
        p.position = c.position;
        p.zNear = c.zNear;
        p.zFar = c.zFar;
        p.sampler = c.name == "DefaultInk" ? "envCubeInk" : "envCube";
    }

    engine.world().add<SunShadow>(engine.world().create());
    engine.world().add<SceneFx>(engine.world().create()).cloudVelocity = light.cloudVelocity;

    return mapScene;
}
