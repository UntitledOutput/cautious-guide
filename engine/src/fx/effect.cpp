#include "fx/effect.hpp"

#include "io/logger.hpp"
#include "scene/transform.hpp"
#include "scene/transform_system.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace fx
{
    namespace
    {
        using json = nlohmann::json;

        constexpr float sim_step = 1.0f / 60.0f;

        u32 hash(u32 x)
        {
            x ^= x >> 16;
            x *= 0x7feb352du;
            x ^= x >> 15;
            x *= 0x846ca68bu;
            x ^= x >> 16;
            return x;
        }

        json vec(math::vec3 v) { return {v.x, v.y, v.z}; }
        json vec(math::vec4 v) { return {v.x, v.y, v.z, v.w}; }

        math::vec3 read3(const json& j, const char* key, math::vec3 fallback)
        {
            const auto it = j.find(key);
            if (it == j.end() || !it->is_array() || it->size() != 3)
                return fallback;
            return {(*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>()};
        }

        math::vec4 read4(const json& j, const char* key, math::vec4 fallback)
        {
            const auto it = j.find(key);
            if (it == j.end() || !it->is_array() || it->size() != 4)
                return fallback;
            return {(*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>(), (*it)[3].get<float>()};
        }

        const char* shape_name(EmitShape s)
        {
            switch (s)
            {
                case EmitShape::Sphere:
                    return "sphere";
                case EmitShape::Disc:
                    return "disc";
                case EmitShape::Cone:
                    return "cone";
                default:
                    return "point";
            }
        }

        EmitShape shape_from(std::string_view s)
        {
            if (s == "sphere")
                return EmitShape::Sphere;
            if (s == "disc")
                return EmitShape::Disc;
            if (s == "cone")
                return EmitShape::Cone;
            return EmitShape::Point;
        }

        const char* mesh_name(EffectMesh m)
        {
            switch (m)
            {
                case EffectMesh::Cube:
                    return "cube";
                case EffectMesh::Billboard:
                    return "billboard";
                default:
                    return "sphere";
            }
        }

        EffectMesh mesh_from(std::string_view s)
        {
            if (s == "cube")
                return EffectMesh::Cube;
            if (s == "billboard")
                return EffectMesh::Billboard;
            return EffectMesh::Sphere;
        }

        constexpr const char* facing_names[] = {"velocity", "camera", "stretched"};
        constexpr const char* sprite_names[] = {"legacy", "circle", "soft", "rect", "triangle", "texture"};
        constexpr const char* pick_names[] = {"all", "random", "cycle", "seed"};

        template <typename E, size_t N>
        E enum_from(std::string_view s, const char* const (&names)[N], E fallback)
        {
            for (size_t i = 0; i < N; ++i)
                if (s == names[i])
                    return E(i);
            return fallback;
        }

        json emitter_json(const EmitterDef& e)
        {
            json color = json::array();
            for (const ColorKey& k : e.color)
                color.push_back({k.t, k.color.x, k.color.y, k.color.z, k.color.w});
            json size = json::array();
            for (const SizeKey& k : e.sizeOverLife)
                size.push_back({k.t, k.size});
            return {{"name", e.name},
                    {"enabled", e.enabled},
                    {"delay", e.delay},
                    {"duration", e.duration},
                    {"burst", e.burst},
                    {"rate", e.rate},
                    {"capacity", e.capacity},
                    {"lifetime", e.lifetime},
                    {"lifetimeJitter", e.lifetimeJitter},
                    {"speed", e.speed},
                    {"spread", e.spread},
                    {"shape", shape_name(e.shape)},
                    {"radius", e.radius},
                    {"coneAngle", e.coneAngle},
                    {"direction", vec(e.direction)},
                    {"alongNormal", e.alongNormal},
                    {"offset", vec(e.offset)},
                    {"gravity", vec(e.gravity)},
                    {"gravityDelay", e.gravityDelay},
                    {"drag", e.drag},
                    {"size", e.size},
                    {"sizeJitter", e.sizeJitter},
                    {"color", color},
                    {"sizeOverLife", size},
                    {"tint", vec(e.tint)},
                    {"teamColor", e.teamColor},
                    {"mesh", mesh_name(e.mesh)},
                    {"facing", facing_names[size_t(e.facing)]},
                    {"sprite", sprite_names[size_t(e.sprite)]},
                    {"texture", e.texture},
                    {"unlit", e.unlit},
                    {"onTop", e.onTop},
                    {"additive", e.additive},
                    {"intensity", e.intensity},
                    {"stretch", e.stretch},
                    {"softness", e.softness},
                    {"rotation", e.rotation},
                    {"rotationJitter", e.rotationJitter},
                    {"spin", e.spin},
                    {"spinJitter", e.spinJitter},
                    {"spinEitherWay", e.spinEitherWay},
                    {"collide", e.collide},
                    {"collisionMask", e.collisionMask},
                    {"collisionRadius", e.collisionRadius},
                    {"bounce", e.bounce},
                    {"maxBounces", e.maxBounces},
                    {"lifetimeLoss", e.lifetimeLoss},
                    {"paint", e.paint},
                    {"paintSize", e.paintSize}};
        }

        EmitterDef emitter_from(const json& j)
        {
            EmitterDef e;
            e.name = j.value("name", e.name);
            e.enabled = j.value("enabled", e.enabled);
            e.delay = j.value("delay", e.delay);
            e.duration = j.value("duration", e.duration);
            e.burst = j.value("burst", e.burst);
            e.rate = j.value("rate", e.rate);
            e.capacity = std::clamp(j.value("capacity", e.capacity), 1u, 65536u);
            e.lifetime = j.value("lifetime", e.lifetime);
            e.lifetimeJitter = j.value("lifetimeJitter", e.lifetimeJitter);
            e.speed = j.value("speed", e.speed);
            e.spread = j.value("spread", e.spread);
            e.shape = shape_from(j.value("shape", std::string("point")));
            e.radius = j.value("radius", e.radius);
            e.coneAngle = j.value("coneAngle", e.coneAngle);
            e.direction = read3(j, "direction", e.direction);
            e.alongNormal = j.value("alongNormal", e.alongNormal);
            e.offset = read3(j, "offset", e.offset);
            e.gravity = read3(j, "gravity", e.gravity);
            e.gravityDelay = j.value("gravityDelay", e.gravityDelay);
            e.drag = j.value("drag", e.drag);
            e.size = j.value("size", e.size);
            e.sizeJitter = j.value("sizeJitter", e.sizeJitter);
            for (const json& k : j.value("color", json::array()))
                if (k.is_array() && k.size() == 5)
                    e.color.push_back({k[0].get<float>(),
                                       {k[1].get<float>(), k[2].get<float>(), k[3].get<float>(), k[4].get<float>()}});
            for (const json& k : j.value("sizeOverLife", json::array()))
                if (k.is_array() && k.size() == 2)
                    e.sizeOverLife.push_back({k[0].get<float>(), k[1].get<float>()});
            e.tint = read4(j, "tint", e.tint);
            e.teamColor = j.value("teamColor", e.teamColor);
            e.mesh = mesh_from(j.value("mesh", std::string("sphere")));
            e.facing = enum_from(j.value("facing", std::string()), facing_names, e.facing);
            e.sprite = enum_from(j.value("sprite", std::string()), sprite_names, e.sprite);
            e.texture = j.value("texture", e.texture);
            e.unlit = j.value("unlit", e.unlit);
            e.onTop = j.value("onTop", e.onTop);
            e.additive = j.value("additive", e.additive);
            e.intensity = j.value("intensity", e.intensity);
            e.stretch = j.value("stretch", e.stretch);
            e.softness = j.value("softness", e.softness);
            e.rotation = j.value("rotation", e.rotation);
            e.rotationJitter = j.value("rotationJitter", e.rotationJitter);
            e.spin = j.value("spin", e.spin);
            e.spinJitter = j.value("spinJitter", e.spinJitter);
            e.spinEitherWay = j.value("spinEitherWay", e.spinEitherWay);
            e.collide = j.value("collide", e.collide);
            e.collisionMask = j.value("collisionMask", e.collisionMask);
            e.collisionRadius = j.value("collisionRadius", e.collisionRadius);
            e.bounce = j.value("bounce", e.bounce);
            e.maxBounces = j.value("maxBounces", e.maxBounces);
            e.lifetimeLoss = j.value("lifetimeLoss", e.lifetimeLoss);
            e.paint = j.value("paint", e.paint);
            e.paintSize = j.value("paintSize", e.paintSize);
            return e;
        }

        math::quat frame_for(math::vec3 normal)
        {
            const float len = math::length(normal);
            if (len < 1e-5f)
                return math::quat::identity();
            const math::vec3 n = normal / len;
            if (math::dot(n, math::vec3{0, 1, 0}) < -0.9999f)
                return math::angle_axis(3.14159265f, {1, 0, 0});
            return math::from_to({0, 1, 0}, n);
        }

        u32 entity_key(ecs::Entity e) { return e.index; }
    }

    float SoundCue::end() const
    {
        if (pick != SoundPick::All || clips.size() < 2)
            return time;
        return time + std::max(interval, 0.0f) * float(clips.size() - 1);
    }

    u32 sound_pick(const SoundCue& cue, u32 seed, u32 spawnSeed, u32 counter)
    {
        const u32 n = u32(cue.clips.size());
        if (n == 0)
            return 0;
        switch (cue.pick)
        {
            case SoundPick::Cycle:
                return counter % n;
            case SoundPick::Seed:
                return spawnSeed % n;
            default:
                return hash(seed) % n;
        }
    }

    const char* sound_pick_name(SoundPick p) { return pick_names[size_t(p)]; }

    float EffectDef::duration() const
    {
        if (length > 0.0f)
            return length;
        float end = 0.0f;
        for (const EmitterDef& e : emitters)
            if (e.enabled)
                end = std::max(end, e.emit_end() + e.lifetime);
        for (const SoundCue& s : sounds)
            end = std::max(end, s.end());
        return std::max(end, sim_step);
    }

    float EffectDef::period() const
    {
        if (length > 0.0f)
            return length;
        float end = 0.0f;
        for (const EmitterDef& e : emitters)
            if (e.enabled)
                end = std::max(end, e.emit_end() + sim_step);
        for (const SoundCue& s : sounds)
            end = std::max(end, s.end() + sim_step);
        return std::max(end, sim_step);
    }

    std::string effect_to_json(const EffectDef& def)
    {
        json j;
        j["version"] = 1;
        j["name"] = def.name;
        j["length"] = def.length;
        j["loop"] = def.loop;
        j["emitters"] = json::array();
        for (const EmitterDef& e : def.emitters)
            j["emitters"].push_back(emitter_json(e));
        j["sounds"] = json::array();
        for (const SoundCue& s : def.sounds)
            j["sounds"].push_back({{"time", s.time},
                                   {"clips", s.clips},
                                   {"pick", pick_names[size_t(s.pick)]},
                                   {"interval", s.interval},
                                   {"volume", s.volume},
                                   {"pitch", s.pitch},
                                   {"pitchJitter", s.pitchJitter},
                                   {"spatial", s.spatial}});
        return j.dump(2);
    }

    bool effect_from_json(std::string_view text, EffectDef& out, std::string* error)
    {
        try
        {
            const json j = json::parse(text);
            EffectDef def;
            def.name = j.value("name", out.name);
            def.length = j.value("length", 0.0f);
            def.loop = j.value("loop", false);
            for (const json& e : j.value("emitters", json::array()))
                def.emitters.push_back(emitter_from(e));
            for (const json& s : j.value("sounds", json::array()))
            {
                SoundCue cue;
                cue.time = s.value("time", 0.0f);
                for (const json& c : s.value("clips", json::array()))
                    if (c.is_string() && !c.get<std::string>().empty())
                        cue.clips.push_back(c.get<std::string>());
                if (const std::string clip = s.value("clip", ""); !clip.empty() && cue.clips.empty())
                    cue.clips.push_back(clip);
                cue.pick = enum_from(s.value("pick", std::string()), pick_names, SoundPick::Random);
                cue.interval = s.value("interval", 0.0f);
                cue.volume = s.value("volume", 1.0f);
                cue.pitch = s.value("pitch", 1.0f);
                cue.pitchJitter = s.value("pitchJitter", 0.0f);
                cue.spatial = s.value("spatial", true);
                def.sounds.push_back(std::move(cue));
            }
            def.revision = out.revision + 1;
            out = std::move(def);
            return true;
        }
        catch (const std::exception& e)
        {
            if (error)
                *error = e.what();
            return false;
        }
    }

    EffectMgr::EffectMgr(ParticleMgr& p, EffectMeshes m) : particles(p), meshes(m) {}

    void EffectMgr::set_directory(std::string d)
    {
        dir = std::move(d);
        while (!dir.empty() && (dir.back() == '/' || dir.back() == '\\'))
            dir.pop_back();
    }

    std::string EffectMgr::path_for(std::string_view name) const { return dir + "/" + std::string(name) + ".json"; }

    void EffectMgr::load_all()
    {
        std::error_code ec;
        for (const auto& file : std::filesystem::directory_iterator(dir, ec))
        {
            if (file.path().extension() != ".json")
                continue;
            entry(file.path().stem().string());
        }
    }

    std::vector<std::string> EffectMgr::names() const
    {
        std::vector<std::string> out;
        out.reserve(entries.size());
        for (const auto& [name, e] : entries)
            if (e.loaded)
                out.push_back(name);
        std::sort(out.begin(), out.end());
        return out;
    }

    EffectMgr::Entry* EffectMgr::entry(std::string_view name)
    {
        if (auto it = entries.find(name); it != entries.end())
            return it->second.loaded ? &it->second : nullptr;
        const std::string key(name);
        Entry& e = entries[key];
        e.def.name = key;
        std::string error;
        if (!reload(key, &error))
        {
            if (!error.empty())
                LOG(Error) << "fx: " << key << ": " << error;
            return nullptr;
        }
        return &entries[key];
    }

    const EffectDef* EffectMgr::find(std::string_view name)
    {
        Entry* e = entry(name);
        return e ? &e->def : nullptr;
    }

    EffectDef* EffectMgr::edit(std::string_view name)
    {
        Entry* e = entry(name);
        return e ? &e->def : nullptr;
    }

    EffectDef& EffectMgr::create(std::string name)
    {
        Entry& e = entries[name];
        e.def = {};
        e.def.name = name;
        e.def.emitters.emplace_back();
        e.def.revision = 1;
        e.loaded = true;
        return e.def;
    }

    bool EffectMgr::rename(std::string_view from, std::string to)
    {
        auto it = entries.find(from);
        if (it == entries.end() || to.empty() || entries.contains(to))
            return false;
        Entry moved = std::move(it->second);
        entries.erase(it);
        moved.def.name = to;
        ++moved.def.revision;
        entries[to] = std::move(moved);
        return true;
    }

    bool EffectMgr::save(std::string_view name, std::string* error)
    {
        Entry* e = entry(name);
        if (!e)
        {
            if (error)
                *error = "unknown effect";
            return false;
        }
        const std::string text = effect_to_json(e->def);
        const auto write = [&](const std::string& folder)
        {
            std::error_code ec;
            std::filesystem::create_directories(folder, ec);
            std::ofstream out(folder + "/" + std::string(name) + ".json", std::ios::binary);
            out << text;
            return bool(out);
        };
        if (!write(dir))
        {
            if (error)
                *error = "couldn't write " + path_for(name);
            return false;
        }
        if (!mirror.empty() && !write(mirror))
            LOG(Warn) << "fx: couldn't mirror " << name << " to " << mirror;
        std::error_code ec;
        e->stamp = std::filesystem::last_write_time(path_for(name), ec);
        return true;
    }

    bool EffectMgr::reload(std::string_view name, std::string* error)
    {
        const std::string key(name);
        Entry& e = entries[key];
        const std::string path = path_for(key);
        std::ifstream in(path, std::ios::binary);
        if (!in)
        {
            if (error)
                error->clear();
            return false;
        }
        std::stringstream buf;
        buf << in.rdbuf();
        e.def.name = key;
        if (!effect_from_json(buf.str(), e.def, error))
            return false;
        e.def.name = key;
        std::error_code ec;
        e.stamp = std::filesystem::last_write_time(path, ec);
        e.loaded = true;
        return true;
    }

    void EffectMgr::touch(std::string_view name)
    {
        if (Entry* e = entry(name))
            ++e->def.revision;
    }

    void EffectMgr::watch(float dt)
    {
        watchTimer += dt;
        if (watchTimer < 0.5f)
            return;
        watchTimer = 0.0f;
        for (auto& [name, e] : entries)
        {
            if (!e.loaded)
                continue;
            std::error_code ec;
            const auto stamp = std::filesystem::last_write_time(path_for(name), ec);
            if (ec || stamp == e.stamp)
                continue;
            std::string error;
            if (reload(name, &error))
                LOG(Info) << "fx: reloaded " << name;
            else
            {
                e.stamp = stamp;
                LOG(Error) << "fx: " << name << ": " << error;
            }
        }
    }

    void EffectMgr::configure(ParticleEmitter& pe, const EmitterDef& e) const
    {
        pe.size = e.size;
        pe.sizeJitter = std::clamp(e.sizeJitter, 0.0f, 1.0f);
        pe.lifetime = std::max(e.lifetime, sim_step);
        pe.lifetimeJitter = std::clamp(e.lifetimeJitter, 0.0f, 1.0f);
        pe.lifetimeLoss = e.lifetimeLoss;
        pe.gravity = {e.gravity.x, e.gravity.y, e.gravity.z, 0.0f};
        pe.gravityDelay = e.gravityDelay;
        pe.drag = e.drag;
        pe.collide = e.collide;
        pe.cpuSim = true;
        pe.collisionMask = e.collisionMask;
        pe.collisionRadius = e.collisionRadius;
        pe.bounce = e.bounce;
        pe.maxBounces = u8(std::clamp(e.maxBounces, 0, 255));
        pe.renderType = e.mesh == EffectMesh::Billboard ? Billboard : Mesh;
        pe.mesh = e.mesh == EffectMesh::Cube ? meshes.cube : meshes.sphere;
        pe.colorOverLife.clear();
        for (const ColorKey& k : e.color)
            pe.colorOverLife.push_back({k.t, k.color});
        std::sort(pe.colorOverLife.begin(), pe.colorOverLife.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
        pe.sizeOverLife.clear();
        for (const SizeKey& k : e.sizeOverLife)
            pe.sizeOverLife.push_back({k.t, k.size});
        std::sort(pe.sizeOverLife.begin(), pe.sizeOverLife.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
        constexpr float deg = 0.01745329f;
        pe.rotation = e.rotation * deg;
        pe.rotationJitter = std::max(e.rotationJitter, 0.0f) * deg;
        pe.spin = e.spin * deg;
        pe.spinJitter = std::max(e.spinJitter, 0.0f) * deg;
        pe.spinEitherWay = e.spinEitherWay;

        ParticleLook look;
        look.facing = e.mesh == EffectMesh::Billboard ? e.facing : ParticleFacing::Velocity;
        look.sprite = e.sprite;
        look.unlit = e.unlit;
        look.onTop = e.onTop;
        look.additive = e.additive;
        look.intensity = e.intensity;
        look.stretch = e.stretch;
        look.softness = e.softness;
        if (!e.texture.empty() && textureLoader)
            look.texture = textureLoader(e.texture);
        particles.set_look(pe, look);
    }

    ecs::Entity EffectMgr::make_emitter(ecs::World& w, const EffectDef& def, u32 index)
    {
        const EmitterDef& e = def.emitters[index];
        const ecs::Entity id = w.create("Effect: " + def.name);
        ParticleEmitter& pe = w.add<ParticleEmitter>(id, particles.create_emitter(std::max(e.capacity, 1u)));
        configure(pe, e);
        owners[entity_key(id)] = {def.name, index};
        return id;
    }

    ecs::Entity EffectMgr::emitter_for(ecs::World& w, Instance& inst, Entry& entry, u32 index)
    {
        const EffectDef& def = entry.def;
        if (inst.spawn.exclusive)
        {
            if (inst.emitters.size() < def.emitters.size())
                inst.emitters.resize(def.emitters.size(), ecs::null_entity);
            ecs::Entity& id = inst.emitters[index];
            ParticleEmitter* pe = w.alive(id) ? w.try_get<ParticleEmitter>(id) : nullptr;
            if (pe && pe->capacity != std::max(def.emitters[index].capacity, 1u))
            {
                owners.erase(entity_key(id));
                w.destroy(id);
                pe = nullptr;
            }
            if (!pe)
                id = make_emitter(w, def, index);
            else
                configure(*pe, def.emitters[index]);
            return id;
        }

        if (entry.shared.size() < def.emitters.size())
            entry.shared.resize(def.emitters.size());
        Shared& s = entry.shared[index];
        ParticleEmitter* pe = w.alive(s.entity) ? w.try_get<ParticleEmitter>(s.entity) : nullptr;
        if (pe && pe->capacity != std::max(def.emitters[index].capacity, 1u))
        {
            owners.erase(entity_key(s.entity));
            w.destroy(s.entity);
            pe = nullptr;
        }
        if (!pe)
        {
            s.entity = make_emitter(w, def, index);
            s.revision = def.revision;
        }
        else if (s.revision != def.revision)
        {
            configure(*pe, def.emitters[index]);
            s.revision = def.revision;
        }
        return s.entity;
    }

    void EffectMgr::emit_window(ecs::World& w, const graphics::ModelCache& models, Instance& inst, Entry& entry,
                                float from, float to, bool sounds)
    {
        const EffectDef& def = entry.def;
        math::vec3 position = inst.spawn.position;
        math::vec3 normal = inst.spawn.normal;
        if (inst.spawn.attach != ecs::null_entity && w.alive(inst.spawn.attach))
        {
            const math::mat4 m = inst.spawn.node == UINT32_MAX
                                     ? (w.contains<scene::WorldTransform>(inst.spawn.attach)
                                            ? w.get<scene::WorldTransform>(inst.spawn.attach).matrix
                                            : math::mat4::identity())
                                     : scene::node_world_matrix(w, models, inst.spawn.attach, inst.spawn.node);
            position = math::transform_point(m, inst.spawn.position);
            const math::vec3 n = math::transform_dir(m, inst.spawn.normal);
            normal = math::length(n) > 1e-5f ? math::normalize(n) : math::vec3{0, 1, 0};
        }
        const math::quat frame = frame_for(normal);
        const float scale = inst.spawn.scale;
        const u32 base = hash(inst.spawn.seed ^ hash(inst.cycle + 0x9e37u));

        for (u32 i = 0; i < def.emitters.size(); ++i)
        {
            const EmitterDef& e = def.emitters[i];
            if (!e.enabled || inst.stopping)
                continue;

            u32 count = 0;
            u32 serial = 0;
            if (e.burst > 0 && from <= e.delay && e.delay < to)
                count += e.burst;
            if (e.rate > 0.0f && e.duration > 0.0f)
            {
                const float a = std::max(from, e.delay);
                const float b = std::min(to, e.emit_end());
                if (b > a)
                {
                    const auto before = u32(std::floor((a - e.delay) * e.rate));
                    const auto after = u32(std::floor((b - e.delay) * e.rate));
                    count += after - before;
                    serial = after;
                }
            }
            if (count == 0)
                continue;

            const ecs::Entity id = emitter_for(w, inst, entry, i);
            ParticleEmitter& pe = w.get<ParticleEmitter>(id);
            const math::vec3 dir = math::length(e.direction) > 1e-5f ? math::normalize(e.direction)
                                                                      : math::vec3{0, 1, 0};
            const math::vec3 worldDir = e.alongNormal ? math::rotate(frame, dir) : dir;
            const math::vec3 offset = e.alongNormal ? math::rotate(frame, e.offset) : e.offset;
            const math::vec3 vel = worldDir * (e.speed * scale);
            const math::vec4 color = (e.teamColor ? inst.spawn.color : math::vec4{1, 1, 1, 1}) * e.tint;

            EmitRequest r;
            const math::vec3 at = position + offset * scale;
            r.positionCount = {at.x, at.y, at.z, float(count)};
            r.velocitySpread = {vel.x, vel.y, vel.z, e.spread * scale};
            r.color = color;
            r.seed = hash(base ^ hash(i * 7919u + serial * 104729u + 1u));
            r.tag = u32(inst.spawn.team + 1);
            r.radius = e.radius * scale;
            r.shape = e.shape;
            r.axis = e.alongNormal ? normal : dir;
            r.coneAngle = e.coneAngle;
            particles.emit(pe, r);
        }

        if (sounds && !inst.spawn.muted && onSound && !inst.stopping)
            for (u32 i = 0; i < def.sounds.size(); ++i)
            {
                const SoundCue& cue = def.sounds[i];
                if (cue.clips.empty())
                    continue;
                const u32 seed = hash(base + i);
                if (cue.pick == SoundPick::All)
                {
                    for (u32 k = 0; k < cue.clips.size(); ++k)
                    {
                        const float at = cue.time + std::max(cue.interval, 0.0f) * float(k);
                        if (from <= at && at < to)
                            onSound(cue, cue.clips[k], position, hash(seed + k));
                    }
                    continue;
                }
                if (from <= cue.time && cue.time < to)
                {
                    if (entry.soundCounters.size() < def.sounds.size())
                        entry.soundCounters.resize(def.sounds.size(), 0);
                    u32& counter = entry.soundCounters[i];
                    const u32 k = sound_pick(cue, seed, inst.spawn.seed, counter++);
                    onSound(cue, cue.clips[k], position, seed);
                }
            }
    }

    void EffectMgr::advance(ecs::World& w, const graphics::ModelCache& models, Instance& inst, Entry& entry,
                            float dt, bool sounds)
    {
        const EffectDef& def = entry.def;
        float from = inst.time;
        float to = inst.time + dt;
        if (def.loop && !inst.stopping)
        {
            const float period = def.period();
            while (to >= period)
            {
                emit_window(w, models, inst, entry, from, period, sounds);
                to -= period;
                from = 0.0f;
                ++inst.cycle;
            }
            emit_window(w, models, inst, entry, from, to, sounds);
            inst.time = to;
            return;
        }
        emit_window(w, models, inst, entry, from, to, sounds);
        inst.time = to;
    }

    EffectHandle EffectMgr::spawn(ecs::World& w, std::string_view name, const EffectSpawn& s)
    {
        if (world != &w)
            clear();
        world = &w;
        if (!find(name))
            return {};
        u32 index;
        if (!freeList.empty())
        {
            index = freeList.back();
            freeList.pop_back();
        }
        else
        {
            index = u32(instances.size());
            instances.emplace_back();
        }
        Instance& inst = instances[index];
        const u32 generation = inst.generation + 1;
        inst = {};
        inst.generation = generation;
        inst.alive = true;
        inst.effect = std::string(name);
        inst.spawn = s;
        return {index, generation};
    }

    EffectMgr::Instance* EffectMgr::get(EffectHandle h)
    {
        if (h.index >= instances.size())
            return nullptr;
        Instance& inst = instances[h.index];
        return inst.alive && inst.generation == h.generation ? &inst : nullptr;
    }

    const EffectMgr::Instance* EffectMgr::get(EffectHandle h) const
    {
        if (h.index >= instances.size())
            return nullptr;
        const Instance& inst = instances[h.index];
        return inst.alive && inst.generation == h.generation ? &inst : nullptr;
    }

    bool EffectMgr::alive(EffectHandle h) const { return get(h) != nullptr; }

    float EffectMgr::time(EffectHandle h) const
    {
        const Instance* inst = get(h);
        return inst ? inst->time : 0.0f;
    }

    EffectSpawn* EffectMgr::spawn_info(EffectHandle h)
    {
        Instance* inst = get(h);
        return inst ? &inst->spawn : nullptr;
    }

    std::vector<ecs::Entity> EffectMgr::emitters_of(EffectHandle h) const
    {
        const Instance* inst = get(h);
        return inst ? inst->emitters : std::vector<ecs::Entity>{};
    }

    void EffectMgr::stop(EffectHandle h)
    {
        if (Instance* inst = get(h); inst && !inst->stopping)
        {
            inst->stopping = true;
            inst->stopTime = inst->time;
        }
    }

    void EffectMgr::release(ecs::World& w, Instance& inst)
    {
        for (ecs::Entity e : inst.emitters)
            if (w.alive(e))
            {
                owners.erase(entity_key(e));
                w.destroy(e);
            }
        inst.emitters.clear();
        inst.alive = false;
        freeList.push_back(u32(&inst - instances.data()));
    }

    void EffectMgr::kill(ecs::World& w, EffectHandle h)
    {
        if (Instance* inst = get(h))
            release(w, *inst);
    }

    void EffectMgr::seek(ecs::World& w, physics::PhysicsWorld& physicsWorld, const graphics::ModelCache& models,
                         EffectHandle h, float target)
    {
        Instance* inst = get(h);
        if (!inst || !inst->spawn.exclusive)
            return;
        Entry* ent = entry(inst->effect);
        if (!ent)
            return;
        for (ecs::Entity e : inst->emitters)
            if (auto* pe = w.alive(e) ? w.try_get<ParticleEmitter>(e) : nullptr)
                particles.reset_emitter(*pe);
        inst->time = 0.0f;
        inst->cycle = 0;
        inst->stopping = false;
        target = std::max(target, 0.0f);
        float t = 0.0f;
        while (t < target - 1e-5f)
        {
            const float dt = std::min(sim_step, target - t);
            advance(w, models, *inst, *ent, dt, false);
            for (ecs::Entity e : inst->emitters)
                if (auto* pe = w.alive(e) ? w.try_get<ParticleEmitter>(e) : nullptr)
                    particles.step_emitter(w, physicsWorld, e, *pe, dt, false);
            t += dt;
        }
    }

    void EffectMgr::step(ecs::World& w, const graphics::ModelCache& models, EffectHandle h, float dt, bool sounds)
    {
        Instance* inst = get(h);
        if (!inst)
            return;
        if (Entry* ent = entry(inst->effect))
            advance(w, models, *inst, *ent, dt, sounds);
    }

    void EffectMgr::update(ecs::World& w, const graphics::ModelCache& models, float dt)
    {
        if (world != &w)
        {
            clear();
            world = &w;
        }
        for (Instance& inst : instances)
        {
            if (!inst.alive || inst.spawn.exclusive)
                continue;
            Entry* ent = entry(inst.effect);
            if (!ent)
            {
                release(w, inst);
                continue;
            }
            const EffectDef* def = &ent->def;
            advance(w, models, inst, *ent, dt, true);
            float longest = 0.0f;
            for (const EmitterDef& e : def->emitters)
                longest = std::max(longest, e.lifetime);
            const bool finished = inst.stopping ? inst.time - inst.stopTime > longest + 0.1f
                                                : !def->loop && inst.time > def->duration() + 0.1f;
            if (finished)
                release(w, inst);
        }
    }

    void EffectMgr::clear()
    {
        instances.clear();
        freeList.clear();
        for (auto& [name, e] : entries)
        {
            e.shared.clear();
            e.soundCounters.clear();
        }
        owners.clear();
        world = nullptr;
    }

    bool EffectMgr::hit_info(const ParticleHit& h, EffectHitInfo& out)
    {
        const auto it = owners.find(entity_key(h.emitter));
        if (it == owners.end())
            return false;
        const EffectDef* def = find(it->second.effect);
        if (!def || it->second.emitter >= def->emitters.size())
            return false;
        out.effect = def;
        out.emitter = &def->emitters[it->second.emitter];
        out.team = int(h.tag) - 1;
        return true;
    }
}
