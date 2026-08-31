#include "physics/narrowphase.hpp"

#include "physics/geometry.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <optional>

namespace physics
{
    namespace
    {
        using geo::closest_between_segments;
        using geo::closest_on_segment;
        using geo::Segment;

        std::optional<ContactManifold> point_point(math::vec3 pa, float ra, math::vec3 pb, float rb)
        {
            const math::vec3 d = pb - pa;
            const float dist2 = math::dot(d, d);
            const float r = ra + rb;
            if (dist2 >= r * r)
                return std::nullopt;

            const float dist = std::sqrt(dist2);
            const math::vec3 n = dist > 1e-6f ? d / dist : math::vec3{0, 1, 0};
            return ContactManifold{pa + n * ra, n, r - dist};
        }

        std::optional<ContactManifold> point_box(math::vec3 p, float r, math::vec3 boxCenter, math::vec3 h)
        {
            const math::vec3 local = p - boxCenter;
            const math::vec3 q{std::clamp(local.x, -h.x, h.x), std::clamp(local.y, -h.y, h.y),
                               std::clamp(local.z, -h.z, h.z)};
            const math::vec3 d = q - local;
            const float dist2 = math::dot(d, d);
            if (dist2 > r * r)
                return std::nullopt;

            if (dist2 > 1e-8f)
            {
                const float dist = std::sqrt(dist2);
                return ContactManifold{boxCenter + q, d / dist, r - dist};
            }

            int axis = 0;
            float best = h.x - std::abs(local.x);
            for (int i = 1; i < 3; ++i)
            {
                const float f = h[i] - std::abs(local[i]);
                if (f < best)
                {
                    best = f;
                    axis = i;
                }
            }
            math::vec3 n{};
            n[axis] = local[axis] > 0.0f ? -1.0f : 1.0f;
            return ContactManifold{p, n, r + best};
        }

        Segment capsule_segment(const ShapeView& s)
        {
            const math::vec3 up{0.0f, s.c->capsule.halfHeight, 0.0f};
            return {s.center - up, s.center + up};
        }

        std::optional<ContactManifold> sphere_sphere(const ShapeView& a, const ShapeView& b)
        {
            return point_point(a.center, a.c->sphere.radius, b.center, b.c->sphere.radius);
        }

        std::optional<ContactManifold> sphere_box(const ShapeView& s, const ShapeView& bx)
        {
            return point_box(s.center, s.c->sphere.radius, bx.center, bx.c->box.halfExtents);
        }

        std::optional<ContactManifold> capsule_sphere(const ShapeView& cap, const ShapeView& s)
        {
            const math::vec3 p = closest_on_segment(capsule_segment(cap), s.center);
            return point_point(p, cap.c->capsule.radius, s.center, s.c->sphere.radius);
        }

        std::optional<ContactManifold> sphere_capsule(const ShapeView& s, const ShapeView& cap)
        {
            auto m = capsule_sphere(cap, s);
            if (m)
                m->normal = -m->normal;
            return m;
        }

        std::optional<ContactManifold> capsule_capsule(const ShapeView& a, const ShapeView& b)
        {
            math::vec3 ca, cb;
            closest_between_segments(capsule_segment(a), capsule_segment(b), ca, cb);
            return point_point(ca, a.c->capsule.radius, cb, b.c->capsule.radius);
        }

        std::optional<ContactManifold> capsule_box(const ShapeView& cap, const ShapeView& bx)
        {
            const Segment seg = capsule_segment(cap);
            const math::vec3 h = bx.c->box.halfExtents;
            const float lo = std::max(seg.p0.y, bx.center.y - h.y);
            const float hi = std::min(seg.p1.y, bx.center.y + h.y);

            math::vec3 p = cap.center;
            if (lo <= hi)
                p.y = (lo + hi) * 0.5f;
            else
                p.y = seg.p0.y > bx.center.y ? seg.p0.y : seg.p1.y;

            return point_box(p, cap.c->capsule.radius, bx.center, h);
        }

        std::optional<ContactManifold> box_capsule(const ShapeView& bx, const ShapeView& cap)
        {
            auto m = capsule_box(cap, bx);
            if (m)
                m->normal = -m->normal;
            return m;
        }

        std::optional<ContactManifold> box_sphere(const ShapeView& bx, const ShapeView& s)
        {
            auto m = sphere_box(s, bx);
            if (m)
                m->normal = -m->normal;
            return m;
        }

        std::optional<ContactManifold> box_box(const ShapeView& a, const ShapeView& b)
        {
            const math::vec3 d = b.center - a.center;
            const math::vec3 ha = a.c->box.halfExtents, hb = b.c->box.halfExtents;

            int axis = 0;
            float best = FLT_MAX;
            for (int i = 0; i < 3; ++i)
            {
                const float o = ha[i] + hb[i] - std::abs(d[i]);
                if (o <= 0.0f)
                    return std::nullopt;
                if (o < best)
                {
                    best = o;
                    axis = i;
                }
            }
            math::vec3 n{};
            n[axis] = d[axis] >= 0.0f ? 1.0f : -1.0f;
            return ContactManifold{a.center + d * 0.5f, n, best};
        }

        std::optional<ContactManifold> to_manifold(const std::optional<MeshHit>& h, const ShapeView& m, bool flip)
        {
            if (!h)
                return std::nullopt;
            ContactManifold out{h->point + m.center, flip ? -h->normal : h->normal, h->depth};
            out.surface = m.mesh->attribute(h->triangle);
            return out;
        }

        std::optional<ContactManifold> sphere_mesh(const ShapeView& s, const ShapeView& m)
        {
            if (!m.mesh)
                return std::nullopt;
            return to_manifold(m.mesh->collide_sphere(s.center - m.center, s.c->sphere.radius), m, false);
        }

        std::optional<ContactManifold> mesh_sphere(const ShapeView& m, const ShapeView& s)
        {
            if (!m.mesh)
                return std::nullopt;
            return to_manifold(m.mesh->collide_sphere(s.center - m.center, s.c->sphere.radius), m, true);
        }

        std::optional<ContactManifold> capsule_mesh(const ShapeView& cap, const ShapeView& m)
        {
            if (!m.mesh)
                return std::nullopt;
            const Segment seg = capsule_segment(cap);
            return to_manifold(m.mesh->collide_capsule(seg.p0 - m.center, seg.p1 - m.center, cap.c->capsule.radius), m,
                               false);
        }

        std::optional<ContactManifold> mesh_capsule(const ShapeView& m, const ShapeView& cap)
        {
            if (!m.mesh)
                return std::nullopt;
            const Segment seg = capsule_segment(cap);
            return to_manifold(m.mesh->collide_capsule(seg.p0 - m.center, seg.p1 - m.center, cap.c->capsule.radius), m,
                               true);
        }

        constexpr size_t kShapes = size_t(ShapeType::Count);
        constexpr NarrowFn kNarrow[kShapes][kShapes] = {
            {sphere_sphere, sphere_capsule, sphere_box, sphere_mesh},
            {capsule_sphere, capsule_capsule, capsule_box, capsule_mesh},
            {box_sphere, box_capsule, box_box, nullptr},
            {mesh_sphere, mesh_capsule, nullptr, nullptr},
        };
    }

    NarrowFn narrow_fn(ShapeType a, ShapeType b) { return kNarrow[size_t(a)][size_t(b)]; }
}
