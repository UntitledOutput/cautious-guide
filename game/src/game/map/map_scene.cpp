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

        if (const SarcFile* cmnSzs = pack->find("Env/Cmn.szs"))
            if (const SarcFile* cmnGenvb = find_suffix(*cmnSzs->get_archive(), ".genvb"))
                if (const SarcFile* cmnEnv = cmnGenvb->get_archive()->find("cmn/cmn.baglenv"))
                    scene.env.files["cmn.baglenv"] = aamp::load(cmnEnv->data);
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

    const auto first_enabled = [&](std::string_view listName) -> const aamp::Object*
    {
        const aamp::List* l = aglenv->root.list(listName);
        if (!l)
            return nullptr;
        for (const auto& o : l->objects)
            if (o.get_bool("enable", true))
                return &o;
        return nullptr;
    };

    if (const aamp::Object* sun = first_enabled("DirectionalLight"))
    {
        out.sunDirection = sun->get_vec3("Direction", out.sunDirection);
        out.sunColor = sun->get_vec4("DiffuseColor", out.sunColor);
        out.sunIntensity = sun->get_float("Intensity", out.sunIntensity);
    }

    if (const aamp::Object* hemi = first_enabled("HemisphereLight"))
    {
        out.skyColor = hemi->get_vec4("SkyColor", out.skyColor);
        out.groundColor = hemi->get_vec4("GroundColor", out.groundColor);
        out.hemisphereIntensity = hemi->get_float("Intensity", out.hemisphereIntensity);
    }

    if (const aamp::List* hemis = aglenv->root.list("HemisphereLight"))
        for (const auto& h : hemis->objects)
            if (h.get_bool("enable", true) && h.get_string("name") == "Chara_Amb")
            {
                out.hasCharaHemisphere = true;
                out.charaSkyColor = h.get_vec4("SkyColor", out.charaSkyColor);
                out.charaGroundColor = h.get_vec4("GroundColor", out.charaGroundColor);
                out.charaHemisphereIntensity = h.get_float("Intensity", 1.0f);
                out.charaHemisphereDir = h.get_vec3("Direction", {0, 1, 0});
                break;
            }

    if (const aamp::File* lght = env.get("bglght"))
        if (const aamp::Object* msl = lght->root.object("model_scene_light"))
            out.specularShadowEffect = msl->get_float("specular_shadow_effect", 1.0f);

    if (const aamp::List* fogs = aglenv->root.list("Fog"))
    {
        int index = 0;
        for (const auto& fog : fogs->objects)
        {
            if (!fog.get_bool("enable", true))
                continue;
            if (index == 0)
            {
                out.fogColor = fog.get_vec4("Color", out.fogColor);
                out.fogStart = fog.get_float("Start", out.fogStart);
                out.fogEnd = fog.get_float("End", out.fogEnd);
            }
            else if (index == 1)
            {
                out.fog2Color = fog.get_vec4("Color", out.fog2Color);
                out.fog2Start = fog.get_float("Start", out.fog2Start);
                out.fog2End = fog.get_float("End", out.fog2End);
            }
            ++index;
        }
    }

    if (const aamp::Object* projector = first_enabled("Projector"))
    {
        const float height = projector->get_vec3("view_pos", {0, 1000, 0}).y;
        const float fovy = projector->get_float("fovy", 45.0f) * 3.14159265f / 180.0f;
        out.cloudSize = 2.0f * height * std::tan(fovy * 0.5f);
    }

    if (const aamp::File* shadow = env.get("bgsdw"))
    {
        if (const aamp::Object* proj = shadow->root.object("projection_shadow_0"))
        {
            out.cloudProjector = proj->get_string("proj_name");
            out.cloudEnabled = !out.cloudProjector.empty();
            out.cloudDensity = proj->get_float("density", 1.0f);
            out.cloudScale = proj->get_vec2("bias_scale", {1, 1});
            out.cloudVelocity = proj->get_vec2("anim_trans_vel", {0, 0});
        }
        if (const aamp::Object* seal = shadow->root.object("seal_shadow_parameter"))
        {
            out.sealColor = seal->get_vec4("color", out.sealColor);
            out.sealAlphaMax = seal->get_float("alpha_clamp_max", out.sealAlphaMax);
        }
    }

    if (const aamp::List* blooms = aglenv->root.list("BloomObj"))
        for (const auto& b : blooms->objects)
            if (b.get_bool("enable", true))
            {
                out.bloomEnabled = true;
                out.bloomIntensity = b.get_float("intensity", 0.5f);
                out.bloomIterations = b.get_int("ex_iteration", 5);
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

    const auto light_direction = [&](const std::string& name, math::vec3& toLight) -> bool
    {
        for (const aamp::File* f : {aglenv, env.get("cmn.baglenv")})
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

    if (const aamp::File* ccr = env.get("baglccr"))
    {
        if (const aamp::Object* cc = ccr->root.object("color_correction"))
        {
            out.ccEnabled = cc->get_bool("enable", true);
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
            if (cc->get_bool("toycam_enable", false))
            {
                const math::vec4 level = cc->get_vec4("toycam_level1", {1, 1, 1, 1});
                const math::vec4 mul = cc->get_vec4("toycam_mul_color", {1, 1, 1, 1});
                const float bright = cc->get_float("toycam_brightness", 1.0f);
                out.ccTint = {level.x * mul.x * bright, level.y * mul.y * bright, level.z * mul.z * bright};
                out.ccContrast = cc->get_float("toycam_contrast", 1.0f);
                out.ccSaturation *= cc->get_float("toycam_saturation1", 1.0f);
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
    out.a = color("mTeamAColor", out.a);
    out.b = color("mTeamBColor", out.b);
    out.neutral = color("mTeamNeutralColor", out.neutral);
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
