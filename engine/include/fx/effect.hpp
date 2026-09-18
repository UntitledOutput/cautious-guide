#pragma once

#include "ecs/world.hpp"
#include "fx/particle.hpp"
#include "graphics/model.hpp"
#include "math/vector.hpp"
#include "physics/world.hpp"

#include <algorithm>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace fx
{
    enum class EffectMesh : u8
    {
        Sphere,
        Cube,
        Billboard
    };

    struct ColorKey
    {
        float t = 0.0f;
        math::vec4 color{1, 1, 1, 1};
    };

    struct SizeKey
    {
        float t = 0.0f;
        float size = 1.0f;
    };

    struct EmitterDef
    {
        std::string name = "emitter";
        bool enabled = true;
        float delay = 0.0f;
        float duration = 0.0f;
        u32 burst = 8;
        float rate = 0.0f;
        u32 capacity = 512;
        float lifetime = 0.5f;
        float lifetimeJitter = 0.25f;
        float speed = 60.0f;
        float spread = 60.0f;
        EmitShape shape = EmitShape::Point;
        float radius = 0.0f;
        float coneAngle = 25.0f;
        math::vec3 direction{0, 1, 0};
        bool alongNormal = true;
        math::vec3 offset{0, 0, 0};
        math::vec3 gravity{0, -900, 0};
        float gravityDelay = 0.0f;
        float drag = 1.5f;
        float size = 0.5f;
        float sizeJitter = 0.0f;
        std::vector<ColorKey> color;
        std::vector<SizeKey> sizeOverLife;
        math::vec4 tint{1, 1, 1, 1};
        bool teamColor = true;
        EffectMesh mesh = EffectMesh::Sphere;
        ParticleFacing facing = ParticleFacing::Velocity;
        ParticleSprite sprite = ParticleSprite::Legacy;
        std::string texture;
        bool unlit = false;
        bool onTop = false;
        bool additive = false;
        float intensity = 1.0f;
        float stretch = 0.05f;
        float softness = 0.1f;
        float rotation = 0.0f;
        float rotationJitter = 0.0f;
        float spin = 0.0f;
        float spinJitter = 0.0f;
        bool spinEitherWay = false;
        bool collide = false;
        u32 collisionMask = ~0u;
        float collisionRadius = 0.0f;
        float bounce = 0.0f;
        int maxBounces = 0;
        float lifetimeLoss = 1.0f;
        bool paint = false;
        float paintSize = 3.0f;

        float emit_end() const { return delay + std::max(duration, 0.0f); }
    };

    enum class SoundPick : u8
    {
        All,
        Random,
        Cycle,
        Seed
    };

    struct SoundCue
    {
        float time = 0.0f;
        std::vector<std::string> clips;
        SoundPick pick = SoundPick::Random;
        float interval = 0.0f;
        float volume = 1.0f;
        float pitch = 1.0f;
        float pitchJitter = 0.0f;
        bool spatial = true;

        float end() const;
    };

    u32 sound_pick(const SoundCue& cue, u32 seed, u32 spawnSeed, u32 counter);
    const char* sound_pick_name(SoundPick p);

    struct EffectDef
    {
        std::string name;
        float length = 0.0f;
        bool loop = false;
        std::vector<EmitterDef> emitters;
        std::vector<SoundCue> sounds;
        u32 revision = 0;

        float duration() const;
        float period() const;
    };

    std::string effect_to_json(const EffectDef& def);
    bool effect_from_json(std::string_view text, EffectDef& out, std::string* error = nullptr);

    struct EffectSpawn
    {
        math::vec3 position{0, 0, 0};
        math::vec3 normal{0, 1, 0};
        math::vec4 color{1, 1, 1, 1};
        int team = -1;
        u32 seed = 0;
        float scale = 1.0f;
        ecs::Entity attach = ecs::null_entity;
        u32 node = UINT32_MAX;
        bool exclusive = false;
        bool muted = false;
    };

    struct EffectHandle
    {
        u32 index = UINT32_MAX;
        u32 generation = 0;

        bool valid() const { return index != UINT32_MAX; }
    };

    struct EffectMeshes
    {
        graphics::MeshHandle sphere = graphics::invalid_handle;
        graphics::MeshHandle cube = graphics::invalid_handle;
    };

    struct EffectHitInfo
    {
        const EffectDef* effect = nullptr;
        const EmitterDef* emitter = nullptr;
        int team = -1;
    };

    class EffectMgr
    {
    public:
        EffectMgr(ParticleMgr& particles, EffectMeshes meshes);

        void set_directory(std::string dir);
        void set_mirror_directory(std::string dir) { mirror = std::move(dir); }
        const std::string& directory() const { return dir; }

        void load_all();
        std::vector<std::string> names() const;
        const EffectDef* find(std::string_view name);
        EffectDef* edit(std::string_view name);
        EffectDef& create(std::string name);
        bool rename(std::string_view from, std::string to);
        bool save(std::string_view name, std::string* error = nullptr);
        bool reload(std::string_view name, std::string* error = nullptr);
        void touch(std::string_view name);
        void watch(float dt);

        EffectHandle spawn(ecs::World& w, std::string_view name, const EffectSpawn& s);
        void stop(EffectHandle h);
        void kill(ecs::World& w, EffectHandle h);
        bool alive(EffectHandle h) const;
        float time(EffectHandle h) const;
        EffectSpawn* spawn_info(EffectHandle h);
        void seek(ecs::World& w, physics::PhysicsWorld& physicsWorld, const graphics::ModelCache& models, EffectHandle h,
                  float time);
        std::vector<ecs::Entity> emitters_of(EffectHandle h) const;

        void step(ecs::World& w, const graphics::ModelCache& models, EffectHandle h, float dt, bool sounds = true);
        void update(ecs::World& w, const graphics::ModelCache& models, float dt);
        void clear();

        bool hit_info(const ParticleHit& h, EffectHitInfo& out);

        std::function<void(const SoundCue&, std::string_view clip, math::vec3 position, u32 seed)> onSound;
        std::function<graphics::TextureHandle(std::string_view)> textureLoader;

    private:
        struct Shared
        {
            ecs::Entity entity = ecs::null_entity;
            u32 revision = UINT32_MAX;
        };

        struct Entry
        {
            EffectDef def;
            std::filesystem::file_time_type stamp{};
            bool loaded = false;
            std::vector<Shared> shared;
            std::vector<u32> soundCounters;
        };

        struct NameHash
        {
            using is_transparent = void;
            size_t operator()(std::string_view s) const noexcept { return std::hash<std::string_view>{}(s); }
        };

        struct Instance
        {
            u32 generation = 0;
            bool alive = false;
            bool stopping = false;
            std::string effect;
            EffectSpawn spawn;
            float time = 0.0f;
            float stopTime = 0.0f;
            u32 cycle = 0;
            std::vector<ecs::Entity> emitters;
        };

        struct Owner
        {
            std::string effect;
            u32 emitter = 0;
        };

        std::string path_for(std::string_view name) const;
        Entry* entry(std::string_view name);
        ecs::Entity make_emitter(ecs::World& w, const EffectDef& def, u32 index);
        void configure(ParticleEmitter& pe, const EmitterDef& e) const;
        ecs::Entity emitter_for(ecs::World& w, Instance& inst, Entry& entry, u32 index);
        void emit_window(ecs::World& w, const graphics::ModelCache& models, Instance& inst, Entry& entry,
                         float from, float to, bool sounds);
        void advance(ecs::World& w, const graphics::ModelCache& models, Instance& inst, Entry& entry, float dt,
                     bool sounds);
        Instance* get(EffectHandle h);
        const Instance* get(EffectHandle h) const;
        void release(ecs::World& w, Instance& inst);

        ParticleMgr& particles;
        EffectMeshes meshes;
        std::string dir = "assets/effects";
        std::string mirror;
        std::unordered_map<std::string, Entry, NameHash, std::equal_to<>> entries;
        std::unordered_map<u32, Owner> owners;
        std::vector<Instance> instances;
        std::vector<u32> freeList;
        ecs::World* world = nullptr;
        float watchTimer = 0.0f;
    };
}
