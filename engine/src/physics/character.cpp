#include "physics/world.hpp"
#include "scene/transform.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <vector>

namespace physics
{
    namespace
    {
        constexpr int kSlideIterations = 4;
        constexpr int kDepenetrateIterations = 4;
        constexpr float kSteepestSnap = 1.5f;

        math::vec3 horizontal(math::vec3 v) { return {v.x, 0.0f, v.z}; }

        struct Mover
        {
            const PhysicsWorld& pw;
            ecs::World& w;
            CharacterController& cc;
            CastFilter filter;
            float radius, halfHeight;
            float minGroundY;
            bool blocked = false;
            math::vec3 groundPoint{};

            bool walkable(math::vec3 n) const { return n.y >= minGroundY; }

            bool supports(const CastHit& h, math::vec3 center, math::vec3& groundN) const
            {
                const float bottomY = center.y - halfHeight;
                if (h.point.y > bottomY - 0.01f)
                    return false;

                math::vec3 out = horizontal(h.point - center);
                const float ol = math::length(out);
                out = ol > 1e-6f ? out / ol : math::vec3{};
                const math::vec3 from{h.point.x + out.x * 0.02f, bottomY, h.point.z + out.z * 0.02f};
                const auto ray = pw.raycast(w, from, {0, -1, 0}, bottomY - h.point.y + 0.05f, filter);
                if (ray && walkable(ray->normal))
                    groundN = ray->normal;
                else if (walkable(h.normal))
                    groundN = h.normal;
                else
                    return false;
                return true;
            }

            std::optional<CastHit> cast(math::vec3 pos, math::vec3 dir, float dist) const
            {
                return pw.capsule_cast(w, pos, radius, halfHeight, dir, dist, filter);
            }

            bool note(const CastHit& h, math::vec3 center)
            {
                math::vec3 n;
                if (supports(h, center, n))
                {
                    cc.grounded = true;
                    cc.groundNormal = n;
                    groundPoint = h.point;
                    cc.ground = h.entity;
                    cc.groundSurface = h.surface;
                    return true;
                }
                if (h.normal.y < -0.3f)
                    cc.hitCeiling = true;
                else
                    cc.hitWall = true;
                return false;
            }

            math::vec3 slide(math::vec3 pos, math::vec3 delta, bool flattenWalls, bool stopOnGround)
            {
                math::vec3 firstNormal{};
                for (int i = 0; i < kSlideIterations; ++i)
                {
                    const float len = math::length(delta);
                    if (len < 1e-6f)
                        break;
                    const math::vec3 dir = delta / len;

                    const auto hit = cast(pos, dir, len + cc.skin);
                    if (!hit)
                    {
                        pos += delta;
                        break;
                    }

                    const float travel = std::max(hit->distance - cc.skin, 0.0f);
                    pos += dir * travel;
                    const bool isGround = note(*hit, pos);

                    if (stopOnGround && isGround)
                        break;

                    math::vec3 n = hit->normal;
                    if (flattenWalls && !walkable(n))
                    {
                        blocked = true;
                        n = horizontal(n);
                        const float nl = math::length(n);
                        n = nl > 1e-6f ? n / nl : hit->normal;
                    }

                    math::vec3 remaining = dir * (len - travel);
                    remaining -= n * math::dot(remaining, n);

                    if (i > 0 && math::dot(firstNormal, firstNormal) > 0.0f)
                    {
                        const math::vec3 crease = math::cross(firstNormal, n);
                        const float cl = math::length(crease);
                        if (cl > 1e-4f && math::dot(remaining, firstNormal) < 0.0f)
                        {
                            const math::vec3 cd = crease / cl;
                            remaining = cd * math::dot(remaining, cd);
                        }
                    }
                    firstNormal = n;
                    delta = remaining;
                }
                return pos;
            }

            float snap_reach(math::vec3 pos, math::vec3 side, math::vec3 groundN) const
            {
                const float along = math::length(side);
                if (cc.lookAhead <= 0.0f || along < 1e-6f)
                    return cc.snapDistance;

                const float down = math::dot(groundN, side);
                const float follow = std::clamp(down / std::max(groundN.y, 0.1f), 0.0f, along * kSteepestSnap);
                const float ahead = along * cc.lookAhead;
                const math::vec3 from = pos + side * cc.lookAhead;
                math::vec3 n;
                const auto floor = cast(from, {0, -1, 0}, ahead + cc.skin);
                const bool falls = floor && supports(*floor, from - math::vec3{0, floor->distance, 0}, n) &&
                                   math::dot(n, side) > down + along * 0.01f;
                return cc.snapDistance + (falls ? along * kSteepestSnap : follow);
            }

            static math::vec3 between(math::vec3 a, math::vec3 b)
            {
                return {(a.x + b.x) * 0.5f, std::max(a.y, b.y), (a.z + b.z) * 0.5f};
            }

            math::vec3 depenetrate(math::vec3 pos)
            {
                std::vector<Overlap> hits;
                math::vec3 before = pos, last{};
                for (int i = 0;; ++i)
                {
                    hits.clear();
                    pw.overlap_capsule(w, pos, radius, halfHeight, hits, filter);
                    if (hits.empty())
                        break;
                    if (i == kDepenetrateIterations)
                        return math::dot(last, hits[0].normal) < 0.0f ? between(before, pos) : pos;

                    const Overlap* deepest = &hits[0];
                    for (const Overlap& o : hits)
                        if (o.depth > deepest->depth)
                            deepest = &o;
                    before = pos;
                    last = deepest->normal;
                    pos += last * (deepest->depth + cc.skin);
                }
                return pos;
            }
        };
    }

    void PhysicsWorld::move_character(ecs::World& w, ecs::Entity e, math::vec3 displacement) const
    {
        auto* t = w.try_get<scene::Transform>(e);
        auto* col = w.try_get<Collider>(e);
        auto* cc = w.try_get<CharacterController>(e);
        if (!t || !col || !cc || col->shape != ShapeType::Capsule)
            return;

        const bool wasGrounded = cc->grounded;
        const math::vec3 oldGroundNormal = cc->groundNormal;
        cc->grounded = false;
        cc->hitWall = false;
        cc->hitCeiling = false;

        Mover m{*this,
                w,
                *cc,
                {.mask = cc->mask, .ignore = e},
                col->capsule.radius,
                col->capsule.halfHeight,
                std::cos(cc->maxSlopeDeg * 3.14159265f / 180.0f)};

        math::vec3 pos = m.depenetrate(t->position + col->offset);

        const math::vec3 side = horizontal(displacement);
        if (math::dot(side, side) > 1e-12f)
        {
            m.blocked = false;
            const math::vec3 flat = m.slide(pos, side, true, false);
            const bool blocked = m.blocked;

            math::vec3 chosen = flat;
            if (blocked && wasGrounded && cc->stepHeight > 0.0f)
            {
                const CharacterController before = *cc;

                const auto upHit = m.cast(pos, {0, 1, 0}, cc->stepHeight + cc->skin);
                const float rise = upHit ? std::max(upHit->distance - cc->skin, 0.0f) : cc->stepHeight;
                const math::vec3 along = horizontal(flat - pos);
                const math::vec3 over = along + (side - along) * cc->stepSpeed;
                const math::vec3 stepped = m.slide(pos + math::vec3{0, rise, 0}, over, true, false);

                const auto downHit = m.cast(stepped, {0, -1, 0}, rise + cc->skin * 2.0f);
                const auto movedSq = [&](math::vec3 p)
                {
                    const math::vec3 d = horizontal(p - pos);
                    return math::dot(d, d);
                };

                math::vec3 landN;
                const math::vec3 landed =
                    stepped - math::vec3{0, downHit ? std::max(downHit->distance - cc->skin, 0.0f) : 0.0f, 0};
                const float feetY = pos.y - m.halfHeight - m.radius;
                const bool lowEnough = downHit && downHit->point.y - feetY <= cc->stepHeight + cc->skin;
                if (lowEnough && m.supports(*downHit, landed, landN) && movedSq(stepped) > movedSq(flat) + 1e-6f)
                {
                    chosen = landed;
                    *cc = before;
                    cc->hitWall = false;
                    m.note(*downHit, landed);
                }
                else
                    *cc = before;
            }
            pos = chosen;
        }

        const float dy = displacement.y;
        if (std::abs(dy) > 1e-7f)
            pos = m.slide(pos, {0.0f, dy, 0.0f}, false, dy < 0.0f);

        if (!cc->grounded)
        {
            const bool snap = wasGrounded && dy <= 0.0f;
            const float probe = cc->skin * 2.0f + (snap ? m.snap_reach(pos, side, oldGroundNormal) : 0.0f);
            if (const auto g = m.cast(pos, {0, -1, 0}, probe))
            {
                const math::vec3 at = pos - math::vec3{0, std::max(g->distance - cc->skin, 0.0f), 0};
                math::vec3 n;
                if (m.supports(*g, at, n))
                {
                    if (snap)
                        pos = at;
                    m.note(*g, at);
                }
            }
        }

        t->position = pos - col->offset;
        cc->groundOffset = cc->grounded ? m.groundPoint - t->position : math::vec3{};
    }
}
