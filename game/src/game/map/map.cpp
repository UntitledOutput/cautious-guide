#include "game/map/map.hpp"

#include "animation/animator.hpp"
#include "animation/pose.hpp"
#include "ecs/world.hpp"
#include "formats/bfres/bfres_file.hpp"
#include "formats/kcl.hpp"
#include "formats/sarc.hpp"
#include "game/game.hpp"
#include "game/map/map_scene.hpp"
#include "graphics/model.hpp"
#include "map_internal.hpp"
#include "scene/hierarchy.hpp"
#include "scene/render_system.hpp"
#include "scene/transform.hpp"

#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

MapPrefetch prefetch_map(Engine& engine, const std::string& mapFile)
{
    MapPrefetch out;
    out.scene = load_map_scene(engine, mapFile);
    MapScene& mapScene = out.scene;
    out.mapId = mapScene.fieldName.starts_with("Fld_") ? mapScene.fieldName.substr(4) : mapScene.fieldName;
    StageResources& res = mapScene.resources;
    res.archives.push_back("G:/Model/Fld_" + out.mapId + ".szs");
    auto archive = static_cast<SarcArchive*>(engine.filesystem().read_file_auto(res.archives.back()));

    const SarcFile* entry = &archive->require("Output.bfres");
    out.kcl = archive->require("Fld_" + out.mapId + ".kcl").get_kcl();

    out.mapData = entry->get_bfres()->parse();
    exclude_grates_from_paint(out.mapData.models[0], *out.kcl);
    for (const auto& m : entry->get_bfres()->models)
        out.mapModelNames.push_back(m.name);
    for (const auto& a : entry->get_bfres()->skeletalAnims)
        out.skeletalAnimNames.push_back(a.name);

    out.objects = prefetch_map_objects(engine, mapScene, {"Cmn", "Pnt", "Day"}, res);

    out.skyName = mapScene.env.skyModels.empty() ? "VR_SkyDaytime00" : mapScene.env.skyModels.front();
    res.archives.push_back("G:/Model/" + out.skyName + ".szs");
    auto skyArchive = static_cast<SarcArchive*>(engine.filesystem().read_file_auto(res.archives.back()));
    auto skyBfres = skyArchive->find("Output.bfres")->get_bfres();
    out.skyData = skyBfres->parse().models[0];
    out.skyName = skyBfres->models[0].name;
    for (auto& node : out.skyData.nodes)
        std::erase_if(node.meshes, [&](u32 mi)
                      { return out.skyData.materials[out.skyData.meshes[mi].material].name.starts_with("VRC_"); });

    warm_env_resources(engine);
    return out;
}

MapBuild begin_map_build(MapPrefetch&& data)
{
    MapBuild b;
    b.scene = std::move(data.scene);
    b.data = std::move(data);
    return b;
}

namespace
{
    void build_map_model(Engine& engine, MapBuild& b, size_t i)
    {
        MapPrefetch& data = b.data;
        StageResources& res = b.scene.resources;
        BfresModel& mapData = data.mapData;
        const std::string& modelName = data.mapModelNames[i];
        if (modelName.ends_with("_drcmap"))
            return;

        scene::Transform gt;
        const bool animated = !mapData.models[i].animations.empty();
        auto mapModelHandle = engine.models().generate(modelName, mapData.models[i]);
        mapData.models[i] = {};
        res.models.push_back(mapModelHandle);
        auto model = scene::spawn_model(engine.world(), mapModelHandle, gt);
        engine.world().get<ModelRenderer>(model).castShadow = false;

        if (modelName == "Fld_" + data.mapId)
        {
            b.mainModel = model;
            b.mainHandle = mapModelHandle;
        }

        if (animated)
        {
            engine.world().add<Pose>(model);
            auto& animator = engine.world().add<Animator>(model);
            const std::string autoName = modelName + "_auto";
            for (const std::string& animName : data.skeletalAnimNames)
                if (animName == autoName)
                {
                    AnimationLayer layer;
                    layer.handler.currentAnimation = AnimationRef::from_name(mapModelHandle, animName, engine.models());
                    animator.layers.push_back(std::move(layer));
                }
        }
    }

    void build_map_collision(Engine& engine, fx::PaintMgr& paint, MapBuild& b)
    {
        MapScene& mapScene = b.scene;
        StageResources& res = mapScene.resources;
        const KclFile* kcl = b.data.kcl;
        const ecs::Entity mainMapModel = b.mainModel;
        const graphics::ModelHandle mainMapModelHandle = b.mainHandle;
        scene::Transform gt;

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
            if (g == 0)
            {
                const math::vec3& a = verts[g][verts[g].size() - 3];
                const math::vec3& b = verts[g][verts[g].size() - 2];
                const math::vec3& c = verts[g][verts[g].size() - 1];
                const math::vec3 cr = math::cross(b - a, c - a);
                const float len = math::length(cr);
                if (len > 0.0f && cr.y / len > 0.5f)
                    mapScene.paintArea += len * 0.5f;
            }
        }

        const u32 layers[2] = {L_Ground, L_Grate};
        for (int g = 0; g < 2; ++g)
        {
            if (attrs[g].empty())
                continue;
            auto collider = engine.world().create();
            engine.world().add<scene::Transform>(collider);
            auto& kc = engine.world().add<physics::Collider>(collider);
            kc.shape = physics::ShapeType::Mesh;
            kc.mesh.id = engine.physics().meshes().add(std::move(verts[g]), std::move(indices[g]), std::move(attrs[g]));
            res.collisionMeshes.push_back(kc.mesh.id);
            kc.layer = layers[g];
            if (g == 0)
                engine.world().add<Map>(collider).model = mainMapModel;
        }

        const auto& asset = engine.models().get(mainMapModelHandle);
        auto& paintable = engine.world().add<fx::PaintableObject>(mainMapModel, paint.create_paintable(asset));

        if (asset.collision)
        {
            std::vector<math::vec3> paintVerts = asset.collision->positions;
            for (auto& v : paintVerts)
                v = math::transform_point(m, v);

            auto paintCol = engine.world().create();
            engine.world().add<scene::Transform>(paintCol);
            auto& pc = engine.world().add<physics::Collider>(paintCol);
            pc.shape = physics::ShapeType::Mesh;
            pc.mesh.id = engine.physics().create_mesh(std::move(paintVerts), asset.collision->indices);
            res.collisionMeshes.push_back(pc.mesh.id);
            pc.layer = 1 << 2;
            engine.world().add<Map>(paintCol).model = mainMapModel;
        }

        auto& r = engine.renderer();
        for (auto mat : asset.materials)
        {
            r.set_material_param(mat, "usePaintMap", 1);
            r.set_material_texture(mat, "paintMap", paintable.displayTexture);
            for (int i = 0; i < 4; ++i)
                r.set_material_param(mat, "paintColor" + std::to_string(i), paint.paintColors[i]);
        }

    }

    void build_map_environment(Engine& engine, MapBuild& b)
    {
        MapScene& mapScene = b.scene;
        StageResources& res = mapScene.resources;
        MapPrefetch& data = b.data;
        auto& r = engine.renderer();

        const MapLighting light = mapScene.lighting();
        const auto linear = [](math::vec4 c, float k)
        { return math::vec4{std::pow(c.x, 2.2f) * k, std::pow(c.y, 2.2f) * k, std::pow(c.z, 2.2f) * k, 0.0f}; };
        const auto raw = [](math::vec4 c, float k) { return math::vec4{c.x * k, c.y * k, c.z * k, 0.0f}; };

        graphics::SceneLighting sl;
        sl.sunDirection = {-light.sunDirection.x, -light.sunDirection.y, -light.sunDirection.z, 0.0f};
        sl.sunColor = raw(light.sunColor, light.sunIntensity);
        sl.skyColor = raw(light.skyColor, light.hemisphereIntensity);
        sl.groundColor = raw(light.groundColor, light.hemisphereIntensity);
        sl.fogColor = raw(light.fogColor, 1.0f);
        sl.fogColor.w = light.fogColor.w;
        sl.fogParams = {light.fogStart, light.fogEnd, 0.0f, 0.0f};
        sl.fog2Color = raw(light.fog2Color, 1.0f);
        sl.fog2Color.w = light.fog2Color.w;
        sl.fog2Params = {light.fog2Start, light.fog2End, 0.0f, 0.0f};

        const graphics::TextureHandle cloudTex =
            light.cloudEnabled ? load_env_texture(engine, "gambit_cloud", res) : graphics::invalid_handle;
        if (cloudTex != graphics::invalid_handle)
            r.set_global_texture("cloudMap", cloudTex);
        sl.cloudParams = {1.0f / light.cloudSize, light.cloudDensity, cloudTex != graphics::invalid_handle ? 1.0f : 0.0f,
                          0.0f};
        sl.cloudScroll = {0.0f, 0.0f, light.cloudScale.x, light.cloudScale.y};

        sl.blobShadow = {0.0f, 0.0f, 0.0f, 6.0f};
        sl.blobParams = {light.sealAlphaMax, 12.0f, 1.0f, 0.0f};

        sl.ccParams = {light.ccSaturation, light.ccBrightness, light.ccGamma, light.ccEnabled ? 1.0f : 0.0f};
        sl.ccTint = {light.ccLevel1.x, light.ccLevel1.y, light.ccLevel1.z, light.ccContrast};
        sl.ccHue = {light.ccHue, 0.0f, 0.0f, 0.0f};
        sl.ccOffset1 = {light.ccOffset1.x, light.ccOffset1.y, light.ccOffset1.z, light.ccSat1};
        sl.ccOffset2 = {light.ccOffset2.x, light.ccOffset2.y, light.ccOffset2.z, light.ccToyBrightness};
        sl.ccLevel2 = {light.ccLevel2.x, light.ccLevel2.y, light.ccLevel2.z, light.ccSat2};
        sl.ccMul = {light.ccMul.x, light.ccMul.y, light.ccMul.z, light.ccToycam ? 0.0f : 0.0f};

        sl.sunSpecular = {light.sunSpecular.x, light.sunSpecular.y, light.sunSpecular.z, 0.0f};
        sl.sunBackside = raw(light.sunBackside, light.sunIntensity);
        sl.ambientColor = raw(light.ambientColor, light.ambientIntensity);
        if (light.hasShadowDirection)
            sl.shadowLightDir = {light.shadowToLight.x, light.shadowToLight.y, light.shadowToLight.z, 1.0f};

        for (size_t i = 0; i < 4; ++i)
        {
            if (i >= light.fogs.size())
            {
                sl.fogRanges[i] = {0.0f, 0.0f, 0.0f, 0.0f};
                continue;
            }
            const MapLighting::Fog& f = light.fogs[i];
            sl.fogColors[i] = raw(f.color, 1.0f);
            sl.fogColors[i].w = f.color.w;
            sl.fogRanges[i] = {f.start, f.end, f.world ? 2.0f : 1.0f, 0.0f};
            sl.fogDirs[i] = {f.direction.x, f.direction.y, f.direction.z, 0.0f};
        }

        sl.lightScales = {light.bakeLightIntensity, light.emissionIntensity, light.lightPrePassDiffuse,
                          light.lightPrePassSpecular};

        const auto set_lmap = [&](const MapLighting::LightMap& lm, math::vec4& m0, math::vec4& m1, math::vec4& rim,
                                  math::vec4& rimDir, math::vec4& rimColor)
        {
            if (!lm.found)
                return;
            m0 = {lm.hemiMip0, lm.sunMip0, lm.ambMip0, float(lm.sunLut)};
            m1 = {lm.hemiMip1, lm.sunMip1, lm.ambMip1, 0.0f};
            rim = {lm.rimWidth, lm.rimAngle, lm.rimPow, lm.rimEnable && lm.rimFound ? lm.rimEffect : 0.0f};
            rimDir = {lm.rimToLight.x, lm.rimToLight.y, lm.rimToLight.z, 0.0f};
            rimColor = {lm.rimColor.x, lm.rimColor.y, lm.rimColor.z, 0.0f};
        };
        set_lmap(light.lmapStage, sl.lmapStage, sl.lmapStageMip1, sl.rimStage, sl.rimStageLight, sl.rimStageColor);
        set_lmap(light.lmapChara, sl.lmapChara, sl.lmapCharaMip1, sl.rimChara, sl.rimCharaLight, sl.rimCharaColor);

        sl.sealDir = {light.sealDir.x, light.sealDir.y, light.sealDir.z, light.sealForceY0 ? 1.0f : 0.0f};
        sl.sealParams = {light.sealBokeh, light.sealAlphaOut ? 1.0f : 0.0f, light.sealAlphaOutStart, light.sealAlphaOutEnd};
        sl.sealColor = {light.sealColor.x, light.sealColor.y, light.sealColor.z, light.sealAlphaMax};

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
            const graphics::TextureHandle curveTex = r.create_texture({256, 1, lut, graphics::PixelFormat::RGBA8, false, false});
            r.set_global_texture("ccCurve", curveTex);
            const std::vector<byte> lmapLut = light.lmap_lut();
            const graphics::TextureHandle lmapTex = r.create_texture({64, 2, lmapLut, graphics::PixelFormat::RGBA8, false, false});
            r.set_global_texture("lmapLut", lmapTex);
            res.textures.push_back(curveTex);
            res.textures.push_back(lmapTex);
        }
        sl.postParams = {0.0f, light.ccHasCurves ? 1.0f : 0.0f, 1.3f, 0.2f};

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

        r.set_scene_lighting(sl);

        auto& post = r.post_settings();
        post.enabled = true;
        post.bloom = light.bloomEnabled;
        post.bloomIntensity = light.bloomIntensity;
        post.bloomIterations = light.bloomIterations;
        post.bloomThreshold = 0.75f;
        post.dof = light.dofEnabled;
        post.dofStart = light.dofStart;
        post.dofEnd = light.dofEnd;
        post.dofLevel = light.dofLevel;
        post.bloomBalance = light.bloomBalance;
        post.bloomLuminance = light.bloomLuminanceOffset ? light.bloomLuminance : 1.0f;
        post.bloomExpand = light.bloomExpand;
        if (light.hasAutoExposure)
        {
            post.exposureBlendUp = light.aeBlendUp;
            post.exposureBlendDown = light.aeBlendDown;
            post.exposureMid = light.aeMid;
            post.exposureMin = light.aeRangeMin;
            post.exposureMax = light.aeRangeMax;
            post.exposureMeterScale = light.aeScale;
            post.exposureMeterOffset = {0.5f - 0.5f * light.aeScale.x + 0.5f * light.aeOffset.x,
                                        0.5f - 0.5f * light.aeScale.y + 0.5f * light.aeOffset.y};
        }

        scene::Transform skyT;
        skyT.rotation = math::from_euler({0.0f, math::radians(mapScene.info["RotateVR"].as_float()), 0.0f});
        skyT.position.y = mapScene.info["YoffsetVR"].as_float();
        auto skyModelHandle = engine.models().generate(data.skyName, data.skyData);
        res.models.push_back(skyModelHandle);
        scene::spawn_model(engine.world(), skyModelHandle, skyT);
        const bool snapshot = load_snapshot_cubemaps(engine, res);
        for (const MapCubemap& c : mapScene.cubemaps())
        {
            const bool inkCube = c.name == "DefaultInk";
            if (inkCube && snapshot)
                continue;
            auto probe = engine.world().create();
            auto& p = engine.world().add<EnvProbe>(probe);
            p.cube = r.create_cubemap(256);
            p.position = c.position;
            p.zNear = c.zNear;
            p.zFar = c.zFar;
            p.sampler = inkCube ? "envCubeInk" : "envCube";
        }

        engine.world().add<SunShadow>(engine.world().create());
        auto& fx = engine.world().add<SceneFx>(engine.world().create());
        fx.cloudVelocity = light.cloudVelocity;
        fx.projections = light.projections;

        mapScene.sceneCameras = std::move(data.mapData.cameraAnims);
    }
}

bool step_map_build(Engine& engine, fx::PaintMgr& paint, MapBuild& b)
{
    switch (b.stage)
    {
        case 0:
            if (b.index < b.data.mapModelNames.size() && b.index < b.data.mapData.models.size())
            {
                build_map_model(engine, b, b.index++);
                return false;
            }
            if (b.mainModel == ecs::null_entity)
                throw std::runtime_error("map: no Fld_" + b.data.mapId + " model in the field archive");
            b.stage = 1;
            b.index = 0;
            return false;
        case 1:
            if (b.index < b.data.objects.size())
            {
                generate_map_object(engine, b.data.objects[b.index++], b.scene.resources);
                return false;
            }
            b.stage = 2;
            return false;
        case 2:
            spawn_map_objects(engine, b.scene, {"Cmn", "Pnt", "Day"}, b.data.objects, b.scene.resources);
            b.stage = 3;
            return false;
        case 3:
            build_map_collision(engine, paint, b);
            b.stage = 4;
            return false;
        case 4:
            build_map_environment(engine, b);
            b.stage = 5;
            return true;
        default:
            return true;
    }
}

MapScene setup_map(Engine& engine, ecs::Entity map, fx::PaintMgr& paint, MapPrefetch&& data)
{
    MapBuild b = begin_map_build(std::move(data));
    while (!step_map_build(engine, paint, b))
    {
    }
    return std::move(b.scene);
}


void release_stage(Engine& engine, StageResources& resources)
{
    for (graphics::ModelHandle h : resources.models)
        engine.release_model(h);
    for (physics::MeshId id : resources.collisionMeshes)
        engine.release_collision_mesh(id);
    for (graphics::TextureHandle t : resources.textures)
        engine.renderer().destroy_texture(t);
    for (const std::string& path : resources.archives)
        engine.filesystem().release_cached(path);
    resources = {};
}