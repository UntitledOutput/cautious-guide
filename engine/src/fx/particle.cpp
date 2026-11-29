#include "fx/particle.hpp"

#include "core/profiler.hpp"

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

namespace
{
    math::vec3 xyz(const math::vec4& v) { return {v.x, v.y, v.z}; }

    math::vec4 with_w(math::vec3 v, float w) { return {v.x, v.y, v.z, w}; }
}

namespace fx
{
    ParticleMgr::ParticleMgr(graphics::RenderMgr& r, const ParticleShaderContainer& s) : renderer(r), shaders(s)
    {
        const Vertex verts[] = {
            {.position = {-1, -1, 0}, .uv0 = {0, 0}},
            {.position = {1, -1, 0}, .uv0 = {1, 0}},
            {.position = {1, 1, 0}, .uv0 = {1, 1}},
            {.position = {-1, 1, 0}, .uv0 = {0, 1}},
        };
        const u32 idx[] = {0, 1, 2, 2, 3, 0};
        quad = renderer.create_mesh({VertexFormat::Position | VertexFormat::UV0, verts, idx});
    }

    ParticleEmitter ParticleMgr::create_emitter(u32 capacity)
    {
        ParticleEmitter e;
        e.capacity = capacity;

        const std::vector<Particle> dead(capacity, Particle{});
        e.particleBuffer =
            renderer.create_buffer({capacity * sizeof(Particle),
                                    graphics::BufferUsage::Storage,
                                    {reinterpret_cast<const byte*>(dead.data()), dead.size() * sizeof(Particle)}});

        e.material = renderer.create_material(shaders.render);
        renderer.set_material_render_params(e.material, {.blend = true, .depthWrite = false, .cullBack = false});
        return e;
    }

    void ParticleMgr::emit(ParticleEmitter &e, math::vec3 pos, math::vec3 vel, float spread, u32 count,
        math::vec4 color, u32 seed) {
        if (count == 0)
            return;
        e.pending.push_back({{pos.x, pos.y, pos.z, float(count)}, {vel.x, vel.y, vel.z, spread}, color,seed});
    }

    void release_emitter(graphics::RenderMgr& renderer, ParticleEmitter& e)
    {
        renderer.destroy_buffer(e.particleBuffer);
        renderer.destroy_material(e.material);
        e.particleBuffer = graphics::invalid_handle;
        e.material = graphics::invalid_handle;
    }

    void ParticleMgr::emit_cpu(ParticleEmitter& e, const EmitRequest& r)
    {
        std::minstd_rand rng{r.seed};
        std::uniform_real_distribution<float> u01(0.0f, 1.0f), u11(-1.0f, 1.0f);
        const u32 n = std::min(u32(r.positionCount.w), e.capacity);
        for (u32 i = 0; i < n; ++i)
        {
            const math::vec3 dir = math::normalize(math::vec3{u11(rng), u11(rng), u11(rng)} + math::vec3{1e-5f, 0, 0});
            const math::vec3 vel = xyz(r.velocitySpread) + dir * (r.velocitySpread.w * u01(rng));
            const float life = e.lifetime * (1.0f - e.lifetimeJitter * u01(rng));

            u32 slot = e.live;
            if (e.live < e.capacity)
                ++e.live;
            else
            {
                slot = e.head;
                e.head = (e.head + 1) % e.capacity;
            }
            e.cpu[slot] = {with_w(xyz(r.positionCount), life), with_w(vel, e.size), r.color};
            e.cpuBounces[slot] = 0;
            e.cpuAge[slot] = 0.0f;
            e.cpuSeed[slot] = r.seed * 2654435761u + i;
            e.cpuShot[slot] = r.seed;
            e.cpuOrigin[slot] = xyz(r.positionCount);
        }
    }

    void ParticleMgr::simulate_cpu(ecs::World& w, ecs::Entity id, ParticleEmitter& e, float dt)
    {
        const physics::CastFilter filter{e.collisionMask};
        const float damp = std::exp(-e.drag * dt);
        constexpr float skin = 0.001f;

        const auto kill = [&](u32 i)
        {
            const u32 last = e.live - 1;
            e.cpu[i] = e.cpu[last];
            e.cpuBounces[i] = e.cpuBounces[last];
            e.cpuSeed[i] = e.cpuSeed[last];
            e.cpuShot[i] = e.cpuShot[last];
            e.cpuOrigin[i] = e.cpuOrigin[last];
            e.cpuAge[i] = e.cpuAge[last];
            e.cpu[last].position.w = 0.0f;
            --e.live;
        };

        for (u32 i = 0; i < e.live;)
        {
            Particle& p = e.cpu[i];
            float life = p.position.w;
            if (life <= 0.0f)
            {
                kill(i);
                continue;
            }
            life -= dt;

            math::vec3 pos = xyz(p.position);
            const bool falling = e.cpuAge[i] >= e.gravityDelay;
            e.cpuAge[i] += dt;
            math::vec3 vel = (xyz(p.velocitySize) + (falling ? xyz(e.gravity) * dt : math::vec3{0, 0, 0})) * damp;

            const math::vec3 step = vel * dt;
            const float dist = math::length(step);
            if (dist > 1e-6f)
            {
                const math::vec3 dir = step / dist;
                const auto hit = e.collisionRadius > 0.0f
                                     ? physics->sphere_cast(w, pos, e.collisionRadius, dir, dist, filter)
                                     : physics->raycast(w, pos, dir, dist, filter);

                if (hit)
                {
                    pos += dir * hit->distance + hit->normal * skin;
                    hits.push_back({id, hit->entity, hit->point, hit->normal, p.color, e.cpuBounces[i], e.cpuSeed[i],
                                    e.cpuShot[i], e.cpuAge[i], e.cpuOrigin[i]});

                    if (++e.cpuBounces[i] > e.maxBounces)
                        life = 0.0f;
                    else
                        vel -= hit->normal * ((1.0f + e.bounce) * math::dot(vel, hit->normal));

                    life -= e.lifetimeLoss * e.lifetime;
                }
                else
                    pos += step;
            }

            p.position = with_w(pos, life);
            p.velocitySize = with_w(vel, p.velocitySize.w);
            if (life <= 0.0f)
            {
                kill(i);
                continue;
            }
            ++i;
        }
        if (e.head >= std::max(e.live, 1u))
            e.head = 0;
    }

    void ParticleMgr::simulate(ecs::World& world, physics::PhysicsWorld& physicsWorld, float dt)
    {
        physics = &physicsWorld;
        world.view<ParticleEmitter>().each(
            [&](ecs::Entity id, ParticleEmitter& e)
            {
                if (e.capacity == 0 || !e.collide)
                    return;
                if (e.cpu.size() != e.capacity)
                {
                    e.cpu.assign(e.capacity, Particle{});
                    e.cpuBounces.assign(e.capacity, 0);
                    e.cpuAge.assign(e.capacity, 0.0f);
                    e.cpuSeed.assign(e.capacity, 0);
                    e.cpuShot.assign(e.capacity, 0);
                    e.cpuOrigin.assign(e.capacity, math::vec3{});
                    e.live = 0;
                    e.head = 0;
                }
                for (const EmitRequest& r : e.pending)
                    emit_cpu(e, r);
                e.pending.clear();
                simulate_cpu(world, id, e, dt);
                e.cpuDirty = true;
            });
        physics = nullptr;

        if (onHit)
            for (const ParticleHit& h : hits)
                onHit(h);
        hits.clear();
    }

    void ParticleMgr::flush(ecs::World& world, float dt)
    {
        struct Batch
        {
            ParticleEmitter* e;
            u32 offset, count, total;
        };

        std::vector<Batch> batches;
        emitStaging.clear();
        ++frame;

        world.view<ParticleEmitter>().each(
            [&](ecs::Entity, ParticleEmitter& e)
            {
                if (e.capacity == 0 || e.collide || e.pending.empty())
                    return;

                e.idleTime = 0.0f;
                const u32 offset = u32(emitStaging.size());
                u32 total = 0;
                for (EmitRequest r : e.pending)
                {
                    const u32 n = u32(r.positionCount.w);
                    r.positionCount.w = float(total);
                    total += n;
                    emitStaging.push_back(r);
                }
                batches.push_back({&e, offset, u32(e.pending.size()), total});
                e.pending.clear();
            });

        if (!batches.empty())
        {
        }

        double emitters = 0.0, drawn = 0.0;
        world.view<ParticleEmitter>().each(
            [&](ecs::Entity, ParticleEmitter& e)
            {
                if (e.capacity == 0)
                    return;
                emitters += 1.0;

                u32 instances = e.capacity;
                if (e.collide)
                {
                    instances = std::min(e.live, e.capacity);
                    if (e.cpuDirty && instances > 0)
                    {
                        renderer.update_buffer(
                            e.particleBuffer, 0,
                            {reinterpret_cast<const byte*>(e.cpu.data()), size_t(instances) * sizeof(Particle)});
                    }
                    e.cpuDirty = false;
                    if (instances == 0)
                        return;
                }
                else
                {
                    e.idleTime += dt;
                    if (e.idleTime > e.lifetime * 1.5f + 0.5f)
                        return;
                    auto d = renderer.make_dispatch(shaders.update);
                    d.groups = renderer.groups_for(shaders.update, e.capacity);
                    renderer.set_dispatch_buffer(d, "Instances", e.particleBuffer, graphics::Access::ReadWrite);
                    renderer.set_dispatch_param(d, "gravity", e.gravity);
                    renderer.set_dispatch_param(d, "dt", dt);
                    renderer.set_dispatch_param(d, "drag", e.drag);
                    renderer.set_dispatch_param(d, "capacity", e.capacity);
                    renderer.submit_dispatch(std::move(d));
                }

                drawn += double(instances);
                renderer.submit_draw_call({.mesh = e.renderType == Billboard ? quad : e.mesh,
                                           .material = e.material,
                                           .model = math::mat4::identity(),
                                           .instanceCount = instances,
                                           .instanceBuffer = e.particleBuffer});
            });
        prof::Profiler::get().count("particle_emitters", emitters);
        prof::Profiler::get().count("particles_drawn", drawn);
    }
}
