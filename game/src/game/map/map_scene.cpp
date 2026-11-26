#include "game/map/map_scene.hpp"

#include "core/engine.hpp"
#include "formats/bfres/bfres_file.hpp"
#include "formats/sarc.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <initializer_list>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace
{
    std::string lower(std::string s)
    {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        return s;
    }

    std::string extension_of(std::string_view file)
    {
        const size_t dot = file.rfind('.');
        return dot == std::string_view::npos ? std::string{} : std::string(file.substr(dot + 1));
    }

    std::string field_name_of(const std::string& mapFile)
    {
        const size_t last = mapFile.rfind('_');
        const size_t first = mapFile.find('_');
        return last != first && last != std::string::npos ? mapFile.substr(0, last) : mapFile;
    }

    std::string env_archive_of(const std::string& fieldName)
    {
        std::string s = fieldName.starts_with("Fld_") ? fieldName.substr(4) : fieldName;
        while (!s.empty() && std::isdigit(static_cast<unsigned char>(s.back())))
            s.pop_back();
        return s;
    }

    const SarcFile* find_suffix(const SarcArchive& archive, std::string_view suffix)
    {
        for (const auto& f : archive.files)
            if (f.name.ends_with(suffix))
                return &f;
        return nullptr;
    }

    std::vector<std::string> text_lines(std::span<const byte> data)
    {
        std::vector<std::string> out;
        std::string line;
        for (byte c : data)
        {
            if (c == '\n' || c == '\r')
            {
                if (!line.empty())
                    out.push_back(std::move(line));
                line.clear();
            }
            else
                line.push_back(char(c));
        }
        if (!line.empty())
            out.push_back(std::move(line));
        return out;
    }

    float eval_curve(const MapLighting::Curve& c, float x)
    {
        if (c.numUse < 6 || (c.type != 7 && c.type != 10))
            return x;
        const u32 keys = std::min<u32>(c.numUse / 3, 10);
        const auto at = [&](u32 i, int k) { return c.f[i * 3 + k]; };
        if (x <= at(0, 0))
            return at(0, 1);
        for (u32 i = 0; i + 1 < keys; ++i)
        {
            const float x0 = at(i, 0), x1 = at(i + 1, 0);
            if (x > x1)
                continue;
            const float dx = std::max(x1 - x0, 1e-6f);
            const float u = (x - x0) / dx;
            const float scale = c.type == 10 ? dx : 1.0f;
            const float u2 = u * u, u3 = u2 * u;
            return at(i, 1) * (2 * u3 - 3 * u2 + 1) + at(i, 2) * scale * (u3 - 2 * u2 + u) +
                   at(i + 1, 1) * (-2 * u3 + 3 * u2) + at(i + 1, 2) * scale * (u3 - u2);
        }
        return at(keys - 1, 1);
    }

    MapObject read_object(const ByamlNode& n)
    {
        MapObject o;
        o.id = n["Id"].as_string();
        o.unitName = n["UnitConfigName"].as_string();
        o.modelName = n["ModelName"].as_string();
        o.layer = n["LayerConfigName"].as_string();
        o.position = n["Translate"].as_vec3();
        o.rotationDeg = n["Rotate"].as_vec3();
        o.scale = n["Scale"].as_vec3({1, 1, 1});
        o.team = n["Team"].as_int(-1);
        o.node = n;
        return o;
    }

    MapRail read_rail(const ByamlNode& n)
    {
        MapRail r;
        r.id = n["Id"].as_string();
        r.layer = n["LayerConfigName"].as_string();
        r.closed = n["IsClosed"].as_bool();
        for (const auto& p : n["RailPoints"].items)
            r.points.push_back(p["Translate"].as_vec3());
        r.node = n;
        return r;
    }

    void load_env(Engine& engine, MapScene& scene)
    {
        const std::string setting = std::string(scene.info["SceneEnvSetName"].as_string());
        if (!setting.empty())
        {
            const size_t comma = setting.find(',');
            scene.env.archive = setting.substr(0, comma);
            scene.env.name = comma == std::string::npos ? "Common" : setting.substr(comma + 1);
        }
        else
        {
            scene.env.archive = env_archive_of(scene.fieldName);
            scene.env.name = "Common";
        }

        auto pack = static_cast<SarcArchive*>(engine.filesystem().read_file_auto("G:/Pack/Env.pack"));
        const SarcFile* szs = pack->find("Env/" + scene.env.archive + ".szs");
        if (!szs)
        {
            std::cout << "map: no env archive " << scene.env.archive << "\n";
            return;
        }

        const SarcFile* genvbFile = find_suffix(*szs->get_archive(), ".genvb");
        if (!genvbFile)
            return;
        const SarcArchive& genvb = *genvbFile->get_archive();

        const SarcFile* bgenv = find_suffix(genvb, ".bgenv");
        if (!bgenv)
            return;
        const aamp::File envDef = aamp::load(bgenv->data);

        const aamp::List* sets = envDef.root.list("set_array");
        if (!sets)
            return;

        for (const auto& set : sets->lists)
        {
            const aamp::Object* param = set.object("param");
            if (!param || param->get_string("name") != scene.env.name)
                continue;

            const aamp::List* refer = set.list("refer");
            if (!refer)
                break;

            for (const auto& ref : refer->objects)
            {
                const std::string file = ref.get_string("file");
                const SarcFile* data = genvb.find(file);
                if (!data)
                    data = genvb.find(lower(file));
                if (!data)
                {
                    std::cout << "map: env file missing " << file << "\n";
                    continue;
                }

                const std::string ext = extension_of(file);
                if (ext == "txt")
                {
                    const std::string chosen = ref.get_string("name");
                    if (!chosen.empty())
                        scene.env.skyModels.push_back(chosen);
                    for (auto& line : text_lines(data->data))
                        if (!(std::ranges::find(scene.env.skyModels, line) != scene.env.skyModels.end()))
                            scene.env.skyModels.push_back(std::move(line));
                }
                else if (data->data.size() >= 4 && std::memcmp(data->data.data(), "AAMP", 4) == 0)
                    scene.env.files[ext] = aamp::load(data->data);
            }
            break;
        }

        if (!scene.env.files.contains("baglccrex"))
            if (const SarcFile* ccrex = find_suffix(genvb, ".baglccrex"))
                scene.env.files["baglccrex"] = aamp::load(ccrex->data);

        if (const SarcFile* cmnSzs = pack->find("Env/Cmn.szs"))
            if (const SarcFile* cmnGenvb = find_suffix(*cmnSzs->get_archive(), ".genvb"))
            {
                const SarcArchive& cmn = *cmnGenvb->get_archive();
                if (const SarcFile* cmnEnv = cmn.find("cmn/cmn.baglenv"))
                    scene.env.files["cmn.baglenv"] = aamp::load(cmnEnv->data);
                if (const SarcFile* cmnLmap = cmn.find("cmn/cmn.bagllmap"))
                    scene.env.files["cmn.bagllmap"] = aamp::load(cmnLmap->data);
            }
    }
}

const aamp::File* MapEnvSet::get(std::string_view ext) const
{
    const auto it = files.find(std::string(ext));
    return it == files.end() ? nullptr : &it->second;
}

std::vector<const MapObject*> MapScene::objects_in(std::initializer_list<std::string_view> layers) const
{
    std::vector<const MapObject*> out;
    for (const auto& o : objects)
        if (std::find(layers.begin(), layers.end(), o.layer) != layers.end())
            out.push_back(&o);
    return out;
}

std::vector<const MapObject*> MapScene::objects_named(std::string_view unitName) const
{
    std::vector<const MapObject*> out;
    for (const auto& o : objects)
        if (o.unitName == unitName)
            out.push_back(&o);
    return out;
}

MapLighting MapScene::lighting() const
{
    MapLighting out;
    const aamp::File* aglenv = env.get("baglenv");
    if (!aglenv)
        return out;
    const aamp::File* cmnEnv = env.get("cmn.baglenv");

    std::unordered_map<std::string, std::vector<std::string>> setNames;
    if (const aamp::File* envset = env.get("baglenvset"))
    {
        const aamp::List* chosen = nullptr;
        const auto visit = [&](const auto& self, const aamp::List& l) -> void
        {
            const aamp::Object* setting = l.object("setting");
            if (setting && l.list("env_obj_ref_array"))
            {
                const std::string name = setting->get_string("name");
                if (!chosen || (name == "TPS" && out.envSetting != "TPS"))
                {
                    chosen = &l;
                    out.envSetting = name;
                }
                return;
            }
            for (const auto& c : l.lists)
                self(self, c);
        };
        visit(visit, envset->root);
        if (chosen)
            for (const auto& ref : chosen->list("env_obj_ref_array")->objects)
            {
                const std::string name = ref.get_string("name");
                if (!name.empty())
                    setNames[ref.get_string("type")].push_back(name);
            }
    }

    const auto set_names = [&](const std::string& type) -> const std::vector<std::string>*
    {
        const auto it = setNames.find(type);
        return it == setNames.end() || it->second.empty() ? nullptr : &it->second;
    };

    const auto find_named = [&](std::string_view listName, const std::string& name) -> const aamp::Object*
    {
        for (const aamp::File* f : {aglenv, cmnEnv})
        {
            if (!f)
                continue;
            if (const aamp::List* l = f->root.list(listName))
                for (const auto& o : l->objects)
                    if (o.get_string("name") == name && o.get_bool("enable", true))
                        return &o;
        }
        return nullptr;
    };

    const auto first_enabled = [&](std::string_view listName) -> const aamp::Object*
    {
        if (const std::vector<std::string>* names = set_names(std::string(listName)))
            for (const auto& n : *names)
                if (const aamp::Object* o = find_named(listName, n))
                    return o;
        const aamp::List* l = aglenv->root.list(listName);
        if (!l)
            return nullptr;
        for (const auto& o : l->objects)
            if (o.get_bool("enable", true))
                return &o;
        return nullptr;
    };

    const auto light_direction = [&](const std::string& name, math::vec3& toLight) -> bool
    {
        for (const aamp::File* f : {aglenv, cmnEnv})
        {
            if (!f)
                continue;
            const aamp::List* lights = f->root.list("DirectionalLight");
            if (!lights)
                continue;
            for (const auto& l : lights->objects)
                if (l.get_string("name") == name)
                {
                    const math::vec3 d = l.get_vec3("Direction", {0, -1, 0});
                    toLight = {-d.x, -d.y, -d.z};
                    return true;
                }
        }
        return false;
    };

    const auto read_lightmap = [&](const std::string& mapName, MapLighting::LightMap& lm)
    {
        const aamp::File* lmap = env.get("cmn.bagllmap");
        if (!lmap)
            return;
        for (const auto& m : lmap->root.lists)
        {
            const aamp::Object* setting = m.object("setting");
            const aamp::List* refs = m.list("env_obj_ref_array");
            if (!setting || !refs || setting->get_string("name") != mapName)
                continue;
            lm.found = true;
            lm.hemiMip0 = lm.hemiMip1 = lm.sunMip0 = lm.sunMip1 = lm.ambMip0 = lm.ambMip1 = 0.0f;
            std::string lutName;
            for (const auto& r : refs->objects)
            {
                const std::string type = r.get_string("type");
                const std::string name = r.get_string("name");
                const float effect = r.get_float("effect", 1.0f);
                const float m0 = r.get_bool("enable_mip0", true) ? effect : 0.0f;
                const float m1 = r.get_bool("enable_mip1", true) ? effect : 0.0f;
                if (type == "AmbientLight")
                {
                    lm.ambMip0 += m0;
                    lm.ambMip1 += m1;
                }
                else if (name.empty())
                    continue;
                else if (type == "HemisphereLight" && lm.hemiName.empty())
                {
                    lm.hemiName = name;
                    lm.hemiMip0 = m0;
                    lm.hemiMip1 = m1;
                }
                else if (type == "DirectionalLight" && lm.sunName.empty())
                {
                    lm.sunName = name;
                    lm.sunMip0 = m0;
                    lm.sunMip1 = m1;
                    const std::string lut = r.get_string("lut_name");
                    lm.sunLut = lut == "Half-Lambert" ? 1 : lut == "Hemisphere" ? 2 : lut == "Fluffy_LUT" ? 3 : 0;
                    lutName = lut;
                }
            }
            if (const aamp::Object* lp = lmap->root.object("lut_param"); lp && !lutName.empty())
                for (int i = 0; i < 64; ++i)
                {
                    const std::string idx = std::to_string(i);
                    if (lp->get_string("name" + idx, "") != lutName)
                        continue;
                    if (const aamp::Param* c = lp->find("intensity" + idx); c && c->raw.size() >= 128)
                    {
                        std::memcpy(&lm.sunCurve.numUse, c->raw.data(), 4);
                        std::memcpy(&lm.sunCurve.type, c->raw.data() + 4, 4);
                        std::memcpy(lm.sunCurve.f.data(), c->raw.data() + 8, 30 * sizeof(float));
                        lm.hasSunCurve = true;
                    }
                    break;
                }
            lm.rimEnable = setting->get_bool("rim_enable", false);
            lm.rimEffect = setting->get_float("rim_effect", 0.0f);
            lm.rimWidth = setting->get_float("rim_width", 1.0f);
            lm.rimAngle = setting->get_float("rim_angle", 1.0f);
            lm.rimPow = setting->get_float("rim_pow", 1.0f);
            lm.rimLight = setting->get_string("rim_light_ref");
            if (lm.rimEnable && !lm.rimLight.empty())
                if (const aamp::Object* rl = find_named("DirectionalLight", lm.rimLight))
                {
                    const math::vec3 d = rl->get_vec3("Direction", {0, -1, 0});
                    const math::vec4 c = rl->get_vec4("DiffuseColor", {1, 1, 1, 1});
                    const float k = rl->get_float("Intensity", 1.0f);
                    lm.rimFound = true;
                    lm.rimToLight = {-d.x, -d.y, -d.z};
                    lm.rimColor = {c.x * k, c.y * k, c.z * k};
                }
            return;
        }
    };
    read_lightmap("Diffuse", out.lmapStage);
    read_lightmap("Chara_Diffuse", out.lmapChara);

    const aamp::Object* sun = nullptr;
    if (!out.lmapStage.sunName.empty())
        sun = find_named("DirectionalLight", out.lmapStage.sunName);
    if (!sun)
        sun = first_enabled("DirectionalLight");
    if (sun)
    {
        out.sunName = sun->get_string("name");
        out.sunDirection = sun->get_vec3("Direction", out.sunDirection);
        out.sunColor = sun->get_vec4("DiffuseColor", out.sunColor);
        out.sunSpecular = sun->get_vec4("SpecularColor", out.sunSpecular);
        out.sunBackside = sun->get_vec4("BacksideColor", out.sunBackside);
        out.sunIntensity = sun->get_float("Intensity", out.sunIntensity);
    }

    const aamp::Object* hemi = nullptr;
    if (!out.lmapStage.hemiName.empty())
        hemi = find_named("HemisphereLight", out.lmapStage.hemiName);
    if (!hemi)
        hemi = first_enabled("HemisphereLight");
    if (hemi)
    {
        out.skyColor = hemi->get_vec4("SkyColor", out.skyColor);
        out.groundColor = hemi->get_vec4("GroundColor", out.groundColor);
        out.hemisphereIntensity = hemi->get_float("Intensity", out.hemisphereIntensity);
    }

    const std::string charaHemi = out.lmapChara.hemiName.empty() ? "Chara_Amb" : out.lmapChara.hemiName;
    if (const aamp::Object* h = find_named("HemisphereLight", charaHemi))
    {
        out.hasCharaHemisphere = true;
        out.charaSkyColor = h->get_vec4("SkyColor", out.charaSkyColor);
        out.charaGroundColor = h->get_vec4("GroundColor", out.charaGroundColor);
        out.charaHemisphereIntensity = h->get_float("Intensity", 1.0f);
        out.charaHemisphereDir = h->get_vec3("Direction", {0, 1, 0});
    }

    if (const aamp::Object* amb = first_enabled("AmbientLight"))
    {
        out.ambientColor = amb->get_vec4("Color", amb->get_vec4("DiffuseColor", {0, 0, 0, 1}));
        out.ambientIntensity = amb->get_float("Intensity", 1.0f);
    }

    if (const aamp::File* lght = env.get("bglght"))
        if (const aamp::Object* msl = lght->root.object("model_scene_light"))
        {
            out.specularShadowEffect = msl->get_float("specular_shadow_effect", 1.0f);
            out.bakeLightIntensity = msl->get_float("bake_light_intensity", 1.0f);
            out.emissionIntensity = msl->get_float("emission_intensity", 1.0f);
            out.lightPrePassDiffuse = msl->get_float("light_pre_pass_diffuse_intensity", 1.0f);
            out.lightPrePassSpecular = msl->get_float("light_pre_pass_specular_intensity", 1.0f);
            out.lightPrePassShadow = msl->get_float("light_pre_pass_shadow_effect", 0.0f);
        }

    const auto read_fog = [&](const aamp::Object& fog)
    {
        if (out.fogs.size() >= 4)
            return;
        MapLighting::Fog f;
        f.name = fog.get_string("name");
        f.color = fog.get_vec4("Color", f.color);
        f.start = fog.get_float("Start", f.start);
        f.end = fog.get_float("End", f.end);
        f.direction = math::normalize(fog.get_vec3("Direction", {0, 0, -1}));
        f.world = std::abs(f.direction.y) > 0.5f;
        out.fogs.push_back(f);
    };
    if (const std::vector<std::string>* names = set_names("Fog"))
    {
        for (const auto& n : *names)
            if (const aamp::Object* fog = find_named("Fog", n))
                read_fog(*fog);
    }
    else if (const aamp::List* fogs = aglenv->root.list("Fog"))
        for (const auto& fog : fogs->objects)
            if (fog.get_bool("enable", true))
                read_fog(fog);
    if (!out.fogs.empty())
    {
        out.fogColor = out.fogs[0].color;
        out.fogStart = out.fogs[0].start;
        out.fogEnd = out.fogs[0].end;
    }
    if (out.fogs.size() > 1)
    {
        out.fog2Color = out.fogs[1].color;
        out.fog2Start = out.fogs[1].start;
        out.fog2End = out.fogs[1].end;
    }

    if (const aamp::File* shadow = env.get("bgsdw"))
    {
        if (const aamp::Object* depth = shadow->root.object("depth_shadow_parameter_0"))
        {
            out.shadowLightName = depth->get_string("light_name");
            if (!out.shadowLightName.empty())
                out.hasShadowDirection = light_direction(out.shadowLightName, out.shadowToLight);
        }
        for (size_t i = 0; i < 2; ++i)
        {
            const aamp::Object* proj = shadow->root.object("projection_shadow_" + std::to_string(i));
            if (!proj)
                continue;
            MapLighting::Projection& p = out.projections[i];
            p.name = proj->get_string("proj_name");
            p.enabled = !p.name.empty();
            p.scale = proj->get_vec2("bias_scale", {1, 1});
            p.velocity = proj->get_vec2("anim_trans_vel", {0, 0});
            p.swingCycX = proj->get_int("anim_swing_cyc_x", 0);
            p.swingCycY = proj->get_int("anim_swing_cyc_y", 0);
            p.swingAmp = proj->get_vec2("anim_swing_amp", {0, 0});
            p.trans = proj->get_vec2("bias_trans", {0, 0});
            p.rotSpeed = proj->get_float("anim_rot_speed", 0.0f);
            p.rotate = proj->get_float("bias_rotate", 0.0f);
            p.repeat = proj->get_bool("repeat", true);
            p.bright = proj->get_vec4("proj_shadow_bright_color", {1, 1, 1, 1});
            p.density = proj->get_bool("use_density_drc", false) ? proj->get_float("density_drc", 1.0f)
                                                                  : proj->get_float("density", 1.0f);
            if (!p.enabled)
                continue;
            const aamp::Object* projector = find_named("Projector", p.name);
            if (!projector)
                projector = first_enabled("Projector");
            if (projector)
            {
                p.type = projector->get_int("proj_type", 0);
                p.viewPos = projector->get_vec3("view_pos", p.viewPos);
                p.viewAt = projector->get_vec3("view_at", p.viewAt);
                p.viewUp = projector->get_vec3("view_up", p.viewUp);
                p.zNear = projector->get_float("near", p.zNear);
                p.zFar = projector->get_float("far", p.zFar);
                p.aspect = projector->get_float("aspect", p.aspect);
                p.fovy = projector->get_float("fovy", p.fovy);
                p.height = projector->get_float("height", p.height);
            }
        }
        const MapLighting::Projection& p0 = out.projections[0];
        out.cloudProjector = p0.name;
        out.cloudEnabled = p0.enabled;
        out.cloudDensity = p0.density;
        out.cloudScale = p0.scale;
        out.cloudVelocity = p0.velocity;
        out.cloudSize = 2.0f * p0.viewPos.y * std::tan(p0.fovy * 0.5f * 3.14159265f / 180.0f);

        if (const aamp::Object* seal = shadow->root.object("seal_shadow_parameter"))
        {
            out.sealColor = seal->get_vec4("color", out.sealColor);
            out.sealAlphaMax = seal->get_float("alpha_clamp_max", out.sealAlphaMax);
            out.sealDir = seal->get_vec3("light_dir", out.sealDir);
            out.sealBokeh = seal->get_float("texture_bokeh", out.sealBokeh);
            out.sealForceY0 = seal->get_bool("force_y_0", false);
            out.sealAlphaOut = seal->get_bool("enable_alpha_aout", false);
            out.sealAlphaOutStart = seal->get_float("alpha_out_start", out.sealAlphaOutStart);
            out.sealAlphaOutEnd = seal->get_float("alpha_out_end", out.sealAlphaOutEnd);
        }
    }

    if (const aamp::List* blooms = aglenv->root.list("BloomObj"))
        for (const auto& b : blooms->objects)
            if (b.get_bool("enable", true))
            {
                out.bloomEnabled = true;
                out.bloomIntensity = b.get_float("intensity", 0.5f);
                out.bloomIterations = b.get_int("ex_iteration", 5);
                out.bloomBalance = b.get_vec4("threshhold_balance", out.bloomBalance);
                out.bloomLuminanceOffset = b.get_bool("enable_luminance_offset", false);
                out.bloomLuminance = b.get_float("luminance_intensity", 1.0f);
                out.bloomExpand = b.get_float("expand", 1.0f);
                break;
            }

    if (const aamp::List* dofs = aglenv->root.list("DepthOfFieldObj"))
        for (const auto& d : dofs->objects)
            if (d.get_bool("enable", true))
            {
                out.dofEnabled = d.get_bool("far_enable", false);
                out.dofStart = d.get_float("start", out.dofStart);
                out.dofEnd = d.get_float("end", out.dofEnd);
                out.dofLevel = d.get_float("level", out.dofLevel);
                break;
            }

    for (const bool large : {false, true})
        if (const aamp::List* rigs = aglenv->root.list(large ? "OfxLargeLensFlareRig" : "OfxLensFlareRig"))
            for (const auto& r : rigs->objects)
            {
                if (!r.get_bool("enable", true))
                    continue;
                MapLighting::Flare f;
                f.large = large;
                f.name = r.get_string("name");
                f.modelName = r.get_string("ModelName");
                f.bonePrefix = r.get_string("BonePrefix");
                f.materialPrefix = r.get_string("MaterialPrefix");
                f.preset = r.get_int("PresetIdx", 0);
                f.offset = r.get_vec3("Offset", {0, 0, 0});
                f.direction = r.get_vec3("Direction", {0, 0, 1});
                out.flares.push_back(f);
            }

    if (const aamp::File* cube = env.get("baglcube"))
        for (const auto& unitList : cube->root.lists)
        {
            const aamp::Object* unit = unitList.object("cubemap_unit");
            if (!unit || unit->get_string("name") != "DefaultInk")
                continue;
            for (size_t i = 0; i < 16; ++i)
            {
                const aamp::Object* info = unitList.object("illuminantinfo_" + std::to_string(i));
                if (!info || !info->get_bool("enable", true) || info->get_string("refer_tex") != "gambit_sun" ||
                    info->get_int("blend_type", 0) != 0)
                    continue;
                MapLighting::Illuminant il;
                if (!light_direction(info->get_string("refer_entity"), il.toLight))
                    continue;
                const math::vec4 c = info->get_vec4("color", {1, 1, 1, 1});
                il.color = {c.x, c.y, c.z};
                il.intensity = info->get_float("intensity", 0.0f);
                il.radius = info->get_float("scale", 0.1f) / std::max(info->get_float("distance", 20.0f), 1e-3f);
                out.inkIlluminants.push_back(il);
            }
        }

    if (const aamp::File* atex = env.get("baglatex"))
        if (const aamp::Object* ae = atex->root.object("AutoExposure"))
        {
            out.hasAutoExposure = true;
            out.aeBlendUp = ae->get_float("BlendRateUp", out.aeBlendUp);
            out.aeBlendDown = ae->get_float("BlendRateDown", out.aeBlendDown);
            out.aeMid = ae->get_float("ExposureMid", out.aeMid);
            out.aeRangeMin = ae->get_float("RangeMin", out.aeRangeMin);
            out.aeRangeMax = ae->get_float("RangeMax", out.aeRangeMax);
            out.aeOffset = {ae->get_float("VertexOffsetX", 0.0f), ae->get_float("VertexOffsetY", 0.0f)};
            out.aeScale = {ae->get_float("VertexScaleX", 1.0f), ae->get_float("VertexScaleY", 1.0f)};
        }

    const aamp::File* ccr = env.get("baglccr");
    if (!ccr)
        ccr = env.get("baglccrex");
    if (ccr)
    {
        if (const aamp::Object* cc = ccr->root.object("color_correction"))
        {
            out.ccEnabled = cc->get_bool("enable", true);
            out.ccHue = cc->get_float("hue", 0.0f);
            out.ccSaturation = cc->get_float("saturation", 1.0f);
            out.ccBrightness = cc->get_float("brightness", 1.0f);
            out.ccGamma = cc->get_float("gamma", 1.0f);
            if (const aamp::Param* level = cc->find("level"); level && level->raw.size() >= 4 * 128)
            {
                for (size_t i = 0; i < 4; ++i)
                {
                    const byte* src = level->raw.data() + i * 128;
                    std::memcpy(&out.ccCurves[i].numUse, src, 4);
                    std::memcpy(&out.ccCurves[i].type, src + 4, 4);
                    std::memcpy(out.ccCurves[i].f.data(), src + 8, 30 * sizeof(float));
                }
                out.ccHasCurves = true;
            }
            out.ccToycam = cc->get_bool("toycam_enable", false);
            if (out.ccToycam)
            {
                const auto rgb = [&](std::string_view n, math::vec3 fb)
                {
                    const math::vec4 v = cc->get_vec4(n, {fb.x, fb.y, fb.z, 1});
                    return math::vec3{v.x, v.y, v.z};
                };
                out.ccOffset1 = rgb("toycam_offset1", {0, 0, 0});
                out.ccOffset2 = rgb("toycam_offset2", {0, 0, 0});
                out.ccLevel1 = rgb("toycam_level1", {1, 1, 1});
                out.ccLevel2 = rgb("toycam_level2", {1, 1, 1});
                out.ccMul = rgb("toycam_mul_color", {1, 1, 1});
                out.ccSat1 = cc->get_float("toycam_saturation1", 1.0f);
                out.ccSat2 = cc->get_float("toycam_saturation2", 1.0f);
                out.ccToyBrightness = cc->get_float("toycam_brightness", 1.0f);
                out.ccContrast = cc->get_float("toycam_contrast", 1.0f);
                out.ccTint = {out.ccLevel1.x * out.ccMul.x * out.ccToyBrightness,
                              out.ccLevel1.y * out.ccMul.y * out.ccToyBrightness,
                              out.ccLevel1.z * out.ccMul.z * out.ccToyBrightness};
            }
        }
    }
    return out;
}

std::vector<byte> MapLighting::cc_lut(int size) const
{
    std::vector<byte> out(size_t(size) * 4);
    for (int i = 0; i < size; ++i)
    {
        const float x = float(i) / float(size - 1);
        for (int ch = 0; ch < 3; ++ch)
        {
            const float v = ccHasCurves ? eval_curve(ccCurves[3], eval_curve(ccCurves[ch], x)) : x;
            out[size_t(i) * 4 + ch] = byte(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
        }
        out[size_t(i) * 4 + 3] = 255;
    }
    return out;
}

std::vector<byte> MapLighting::lmap_lut(int size) const
{
    std::vector<byte> out(size_t(size) * 2 * 4);
    const LightMap* maps[2] = {&lmapStage, &lmapChara};
    for (int row = 0; row < 2; ++row)
        for (int i = 0; i < size; ++i)
        {
            const float x = float(i) / float(size - 1);
            const float v = maps[row]->hasSunCurve ? eval_curve(maps[row]->sunCurve, x) : x;
            byte* p = out.data() + (size_t(row) * size + i) * 4;
            p[0] = p[1] = p[2] = byte(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
            p[3] = 255;
        }
    return out;
}

std::vector<MapCubemap> MapScene::cubemaps() const
{
    std::vector<MapCubemap> out;
    const aamp::File* cube = env.get("baglcube");
    if (!cube)
        return out;
    for (const auto& l : cube->root.lists)
    {
        const aamp::Object* unit = l.object("cubemap_unit");
        if (!unit || !unit->get_bool("enable", true))
            continue;
        out.push_back({unit->get_string("name"), unit->get_vec3("position"), unit->get_float("near", 1.0f),
                       unit->get_float("far", 50000.0f)});
    }
    return out;
}

TeamColors load_team_colors(Engine& engine, std::string_view set)
{
    TeamColors out;
    auto statics = static_cast<SarcArchive*>(engine.filesystem().read_file_auto("G:/Pack/Static.pack"));
    const SarcFile* file = statics ? statics->find("Parameter/GfxSetting_" + std::string(set) + ".params") : nullptr;
    if (!file)
        return out;

    const TextParams p = load_text_params(file->data);
    const auto color = [&](std::string_view name, math::vec4 fallback)
    {
        const math::vec3 c = p.get_vec3(name, {fallback.x, fallback.y, fallback.z});
        return math::vec4{std::pow(c.x, 2.2f), std::pow(c.y, 2.2f), std::pow(c.z, 2.2f), 1.0f};
    };
    const auto ui = [&](std::string_view name, math::vec4 fallback)
    {
        const math::vec3 c = p.get_vec3(name, {fallback.x, fallback.y, fallback.z});
        return math::vec4{c.x, c.y, c.z, 1.0f};
    };
    out.aUi = ui("mTeamAColor", out.aUi);
    out.bUi = ui("mTeamBColor", out.bUi);
    out.neutralUi = ui("mTeamNeutralColor", out.neutralUi);
    out.a = color("mTeamAColor", out.a);
    out.b = color("mTeamBColor", out.b);
    out.neutral = color("mTeamNeutralColor", out.neutral);
    return out;
}

std::vector<std::string> team_color_sets(Engine& engine, std::string_view prefix)
{
    std::vector<std::string> out;
    auto statics = static_cast<SarcArchive*>(engine.filesystem().read_file_auto("G:/Pack/Static.pack"));
    if (!statics)
        return out;
    const std::string head = "Parameter/GfxSetting_" + std::string(prefix);
    for (const SarcFile& f : statics->files)
        if (f.name.starts_with(head) && f.name.ends_with(".params"))
            out.push_back(f.name.substr(std::string_view("Parameter/GfxSetting_").size(),
                                        f.name.size() - std::string_view("Parameter/GfxSetting_").size() - 7));
    std::sort(out.begin(), out.end());
    return out;
}

MapScene load_map_scene(Engine& engine, const std::string& mapFileName)
{
    MapScene scene;
    scene.fileName = mapFileName;
    scene.fieldName = field_name_of(mapFileName);

    auto statics = static_cast<SarcArchive*>(engine.filesystem().read_file_auto("G:/Pack/Static.pack"));

    if (const SarcFile* mapInfo = statics->find("Mush/MapInfo.byaml"))
    {
        const ByamlNode all = load_byaml(mapInfo->data);
        for (const auto& entry : all.items)
            if (entry["MapFileName"].as_string() == mapFileName)
            {
                scene.info = entry;
                break;
            }
    }
    if (scene.info.is_null())
        std::cout << "map: " << mapFileName << " not in MapInfo\n";

    const SarcFile* mapSzs = statics->find("Map/" + mapFileName + ".szs");
    if (!mapSzs)
        throw std::runtime_error("map: no placement data for " + mapFileName);
    const SarcFile* placementFile = mapSzs->get_archive()->find(mapFileName + ".byaml");
    if (!placementFile)
        throw std::runtime_error("map: no byaml in " + mapFileName + ".szs");

    const ByamlNode placement = load_byaml(placementFile->data);
    for (const auto& o : placement["Objs"].items)
        scene.objects.push_back(read_object(o));
    for (const auto& r : placement["Rails"].items)
        scene.rails.push_back(read_rail(r));

    for (const auto& o : scene.objects)
        if (o.unitName.starts_with("Fld_") && o.layer == "Cmn")
            scene.fieldModels.push_back(o.unitName);
    for (const auto& name : scene.fieldModels)
        if (!name.ends_with("_DV") &&
            std::filesystem::exists(engine.filesystem().resolve_path("G:/Model/" + name + ".szs")))
        {
            scene.fieldName = name;
            break;
        }

    for (const std::string& candidate : {scene.fieldName, field_name_of(mapFileName)})
    {
        const std::string path = "G:/Model/" + candidate + ".szs";
        if (!std::filesystem::exists(engine.filesystem().resolve_path(path)))
            continue;
        scene.resources.archives.push_back(path);
        auto field = static_cast<SarcArchive*>(engine.filesystem().read_file_auto(path));
        if (const SarcFile* paintFile = field->find("paintSetting.params"))
        {
            scene.paint = load_text_params(paintFile->data);
            break;
        }
    }

    load_env(engine, scene);
    return scene;
}