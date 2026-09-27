#include "physics/world.hpp"

#include "graphics/model.hpp"
#include "physics/contact.hpp"
#include "physics/geometry.hpp"
#include "physics/narrowphase.hpp"
#include "scene/transform.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <vector>

namespace physics
{
    namespace
    {
        float inv_mass(const RigidBody* rb) { return rb && rb->type == RigidBody::Type::Dynamic ? rb->invMass : 0.0f; }
    }

    bool mesh_near(const TriangleMesh& mesh, math::vec3 at, math::vec3 center, math::vec3 extent)
    {
        const math::vec3 lo = mesh.bounds_min() + at, hi = mesh.bounds_max() + at;
        for (int i = 0; i < 3; ++i)
            if (center[i] + extent[i] < lo[i] || center[i] - extent[i] > hi[i])
                return false;
        return true;
    }

    void PhysicsWorld::step(ecs::World& w, float dt)
    {
        if (paused_)
            return;
        tracker_.beginStep();
        gather(w);
        integrate(dt);
        collide();
        tracker_.endStep(pending_);
    }

    void PhysicsWorld::flush_events()
    {
        events_.dispatch(pending_);
        pending_.clear();
    }

    void PhysicsWorld::on_destroyed(ecs::Entity e) { tracker_.forget(e, pending_); }

    void PhysicsWorld::reset()
    {
        tracker_.clear();
        pending_.clear();
        bodies_.clear();
    }

    void PhysicsWorld::gather(ecs::World& w)
    {
        bodies_.clear();
        w.view<scene::Transform, Collider>().each([&](ecs::Entity e, scene::Transform& t, Collider& c)
                                                  { bodies_.push_back({e, &t, &c, w.try_get<RigidBody>(e)}); });
    }

    void PhysicsWorld::integrate(float dt)
    {
        for (auto& b : bodies_)
        {
            if (!b.rb || b.rb->type == RigidBody::Type::Static)
                continue;
            if (b.rb->type == RigidBody::Type::Dynamic)
                b.rb->velocity += gravity * (b.rb->gravityScale * dt);
            b.t->position += b.rb->velocity * dt;
        }
    }

    void PhysicsWorld::overlap_capsule(ecs::World& w, math::vec3 center, float radius, float halfHeight,
                                       std::vector<Overlap>& out, const CastFilter& filter) const
    {
        Collider probe;
        probe.shape = ShapeType::Capsule;
        probe.capsule = {radius, halfHeight};
        const ShapeView pv{center, &probe};

        w.view<scene::Transform, Collider>().each(
            [&](ecs::Entity e, scene::Transform& t, Collider& c)
            {
                if (e == filter.ignore || !(c.layer & filter.mask) || (c.isTrigger && !filter.hitTriggers))
                    return;

                const NarrowFn fn = narrow_fn(ShapeType::Capsule, c.shape);
                if (!fn)
                    return;

                const TriangleMesh* tm = c.shape == ShapeType::Mesh ? mesh(c.mesh.id) : nullptr;
                const math::vec3 at = t.position + c.offset;
                if (tm && !mesh_near(*tm, at, center, {radius, radius + halfHeight, radius}))
                    return;
                const ShapeView ov{at, &c, tm};
                if (const auto m = fn(pv, ov))
                    out.push_back({e, -m->normal, m->depth, m->surface});
            });
    }

    void PhysicsWorld::collide()
    {
        auto view_of = [this](const InternalPhysicsBody& b)
        {
            const bool isMesh = b.c->shape == ShapeType::Mesh;
            return ShapeView{b.t->position + b.c->offset, b.c, isMesh ? mesh(b.c->mesh.id) : nullptr};
        };

        const auto next_partner = [this](size_t i, size_t j)
        {
            if (!bodies_[i].rb)
                while (j < bodies_.size() && !bodies_[j].rb)
                    ++j;
            return j;
        };
        if (std::none_of(bodies_.begin(), bodies_.end(), [](const InternalPhysicsBody& b) { return b.rb != nullptr; }))
            return;

        for (size_t i = 0; i < bodies_.size(); ++i)
            for (size_t j = next_partner(i, i + 1); j < bodies_.size(); j = next_partner(i, j + 1))
            {
                InternalPhysicsBody& a = bodies_[i];
                InternalPhysicsBody& b = bodies_[j];

                if (!(a.c->layer & b.c->mask) || !(b.c->layer & a.c->mask))
                    continue;
                if (!a.rb && !b.rb)
                    continue;

                const NarrowFn fn = narrow_fn(a.c->shape, b.c->shape);
                if (!fn)
                    continue;

                const auto m = fn(view_of(a), view_of(b));
                if (!m)
                    continue;

                const bool trigger = a.c->isTrigger || b.c->isTrigger;
                if (!trigger)
                    resolve(a, b, *m);

                tracker_.report({a.e, b.e, a.c->layer, b.c->layer, ContactPhase::Stay, trigger, m->point, m->normal,
                                 m->depth, m->surface});
            }
    }

    void PhysicsWorld::resolve(InternalPhysicsBody& a, InternalPhysicsBody& b, const ContactManifold& m)
    {
        const float ia = inv_mass(a.rb), ib = inv_mass(b.rb);
        const float sum = ia + ib;
        if (sum <= 0.0f)
            return;

        constexpr float slop = 0.01f, percent = 0.8f;
        const math::vec3 corr = m.normal * (std::max(m.depth - slop, 0.0f) * percent / sum);
        a.t->position -= corr * ia;
        b.t->position += corr * ib;

        const math::vec3 va = a.rb ? a.rb->velocity : math::vec3{};
        const math::vec3 vb = b.rb ? b.rb->velocity : math::vec3{};
        const float vn = math::dot(vb - va, m.normal);
        if (vn >= 0.0f)
            return;

        const float e = std::min(a.rb ? a.rb->restitution : 0.0f, b.rb ? b.rb->restitution : 0.0f);
        const float j = -(1.0f + e) * vn / sum;
        if (ia > 0.0f)
            a.rb->velocity -= m.normal * (j * ia);
        if (ib > 0.0f)
            b.rb->velocity += m.normal * (j * ib);

        const math::vec3 rv = (b.rb ? b.rb->velocity : math::vec3{}) - (a.rb ? a.rb->velocity : math::vec3{});
        const math::vec3 vt = rv - m.normal * math::dot(rv, m.normal);
        const float vtLen = math::length(vt);
        if (vtLen < 1e-6f)
            return;

        constexpr float kDefaultFriction = 0.5f;
        const float mu =
            std::sqrt((a.rb ? a.rb->friction : kDefaultFriction) * (b.rb ? b.rb->friction : kDefaultFriction));
        const float jt = std::min(vtLen / sum, mu * j);
        const math::vec3 t = vt / vtLen;
        if (ia > 0.0f)
            a.rb->velocity += t * (jt * ia);
        if (ib > 0.0f)
            b.rb->velocity -= t * (jt * ib);
    }
}
