#pragma once

#include "ecs/world.hpp"
#include "graphics/render.hpp"
#include "graphics/vertex.hpp"
#include "math/vector.hpp"
#include "physics/world.hpp"

#include <functional>
#include <utility>
#include <random>
#include <vector>

namespace fx
{
    struct Particle
    {
        math::vec4 position;
        math::vec4 velocitySize;
        math::vec4 color;
        math::vec4 extra;
    };

    enum class EmitShape : u8
    {
        Point,
        Sphere,
        Disc,
        Cone
    };

    struct EmitRequest
    {
        math::vec4 positionCount;
        math::vec4 velocitySpread;
        math::vec4 color;
        u32 seed = 0;
        u32 tag = 0;
        float radius = 0.0f;
        EmitShape shape = EmitShape::Point;
        math::vec3 axis{0, 1, 0};
        float coneAngle = 0.0f;
    };

    struct ParticleShaderContainer
    {
        graphics::ComputeShaderHandle emit;
        graphics::ComputeShaderHandle update;
        graphics::ShaderHandle render;
    };

    struct ParticleHit
    {
        ecs::Entity emitter;
        ecs::Entity hitEntity;
        math::vec3 position, normal;
        math::vec4 color;
        u8 bounce;
        u32 seed;
        u32 shot = 0;
        float age = 0.0f;
        math::vec3 origin{};
        u32 tag = 0;
    };

    enum ParticleRenderType
    {
        Billboard,
        Mesh
    };

    enum class ParticleFacing : u8
    {
        Velocity,
        Camera,
        Stretched
    };

    enum class ParticleSprite : u8
    {
        Legacy,
        Circle,
        Soft,
        Rect,
        Triangle,
        Texture
    };

    struct ParticleLook
    {
        ParticleFacing facing = ParticleFacing::Velocity;
        ParticleSprite sprite = ParticleSprite::Legacy;
        bool unlit = false;
        bool onTop = false;
        bool additive = false;
        float intensity = 1.0f;
        float stretch = 0.05f;
        float softness = 0.1f;
        graphics::TextureHandle texture = graphics::invalid_handle;
    };

    struct ParticleEmitter
    {
        graphics::BufferHandle particleBuffer = graphics::invalid_handle;
        graphics::MaterialHandle material = graphics::invalid_handle;
        u32 capacity = 0;
        u32 head = 0;
        float size = 0.1f;
        float lifetime = 2.0f;
        std::vector<EmitRequest> pending;

        math::vec4 gravity = {0, -9.8f, 0, 0};
        float drag = 0.5f;

        bool collide = false;
        u32 collisionMask = ~0u;
        float collisionRadius = 0.5f;
        float bounce = 0.4f;
        u8 maxBounces = 3;

        std::vector<Particle> cpu;
        std::vector<u8> cpuBounces;
        std::vector<float> cpuAge;
        float gravityDelay = 0.0f;
        float lifetimeJitter = 0.25f;
        float lifetimeLoss = 0.5f;

        ParticleRenderType renderType = Billboard;
        graphics::MeshHandle mesh = graphics::invalid_handle;

        bool cpuSim = false;
        float sizeJitter = 0.0f;
        std::vector<std::pair<float, math::vec4>> colorOverLife;
        std::vector<std::pair<float, float>> sizeOverLife;

        float rotation = 0.0f;
        float rotationJitter = 0.0f;
        float spin = 0.0f;
        float spinJitter = 0.0f;
        bool spinEitherWay = false;

        std::vector<u32> cpuSeed;
        std::vector<u32> cpuShot;
        std::vector<math::vec3> cpuOrigin;
        std::vector<u32> cpuTag;
        std::vector<math::vec4> cpuBase;
        std::vector<float> cpuSize;
        std::vector<float> cpuLife;

        bool cpuDirty = false;
        u32 live = 0;
        float idleTime = 1e9f;
    };

    void release_emitter(graphics::RenderMgr& renderer, ParticleEmitter& emitter);

    class ParticleMgr
    {
    public:
        ParticleMgr(graphics::RenderMgr& r, const ParticleShaderContainer& s);
        ParticleEmitter create_emitter(u32 capacity);
        void emit(ParticleEmitter &e, math::vec3 pos, math::vec3 vel, float spread, u32 count, math::vec4 color, u32 seed);
        void emit(ParticleEmitter& e, const EmitRequest& request);
        void reset_emitter(ParticleEmitter& e);
        void set_look(ParticleEmitter& e, const ParticleLook& look);
        void step_emitter(ecs::World& world, physics::PhysicsWorld& physicsWorld, ecs::Entity id, ParticleEmitter& e,
                          float dt, bool reportHits);

        void simulate(ecs::World& world, physics::PhysicsWorld& physicsWorld, float dt);
        void flush(ecs::World& world, float dt);
        std::function<void(const ParticleHit&)> onHit;

    private:
        graphics::RenderMgr& renderer;
        ParticleShaderContainer shaders;
        graphics::BufferHandle emitBuffer = graphics::invalid_handle;
        std::vector<EmitRequest> emitStaging;
        graphics::MeshHandle quad;
        u32 frame = 0;

        void emit_cpu(ParticleEmitter& e, const EmitRequest& r);
        void simulate_cpu(ecs::World& w, ecs::Entity id, ParticleEmitter& e, float dt);
        void run_cpu(ecs::World& w, ecs::Entity id, ParticleEmitter& e, float dt);

        physics::PhysicsWorld* physics = nullptr;
        std::minstd_rand rng{1234};
        std::vector<ParticleHit> hits;
    };
}
