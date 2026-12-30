#include "physics/mesh.hpp"

#include "graphics/model.hpp"
#include "physics/geometry.hpp"

#include <cstring>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <memory>
#include <numeric>
#include <optional>
#include <span>
#include <vector>

namespace physics
{
    using namespace geo;

    namespace
    {
        constexpr u32 kLeafSize = 4;
        constexpr int kMaxDepth = 30;
        constexpr float kEps = 1e-6f;
    }

    TriangleMesh::TriangleMesh(std::vector<math::vec3> vertices, std::vector<u32> indices, std::vector<u16> attributes)
        : vertices_(std::move(vertices))
        , indices_(std::move(indices))
        , attributes_(std::move(attributes))
    {
        indices_.resize(indices_.size() - indices_.size() % 3);
        tris_.resize(triangle_count());
        std::iota(tris_.begin(), tris_.end(), 0u);

        if (tris_.empty())
            return;
        normals_.resize(tris_.size());
        for (u32 t = 0; t < u32(normals_.size()); ++t)
        {
            math::vec3 a, b, c;
            corners(t, a, b, c);
            const math::vec3 n = math::cross(b - a, c - a);
            const float len = math::length(n);
            normals_[t] = len < kEps ? math::vec3{} : n / len;
        }
        nodes_.reserve(tris_.size() * 2 / kLeafSize + 1);
        nodes_.emplace_back();
        build_node(0, 0, u32(tris_.size()), 0);
    }

    u64 TriangleMesh::content_hash() const
    {
        u64 h = 1469598103934665603ull;
        const auto mix = [&](const void* data, size_t bytes)
        {
            const auto* words = static_cast<const unsigned char*>(data);
            for (; bytes >= sizeof(u32); bytes -= sizeof(u32), words += sizeof(u32))
            {
                u32 word;
                std::memcpy(&word, words, sizeof(word));
                h = (h ^ word) * 1099511628211ull;
            }
            for (; bytes > 0; --bytes, ++words)
                h = (h ^ *words) * 1099511628211ull;
        };
        mix(vertices_.data(), vertices_.size() * sizeof(math::vec3));
        mix(indices_.data(), indices_.size() * sizeof(u32));
        mix(attributes_.data(), attributes_.size() * sizeof(u16));
        return h;
    }

    void TriangleMesh::corners(u32 tri, math::vec3& a, math::vec3& b, math::vec3& c) const
    {
        a = vertices_[indices_[tri * 3 + 0]];
        b = vertices_[indices_[tri * 3 + 1]];
        c = vertices_[indices_[tri * 3 + 2]];
    }

    void TriangleMesh::build_node(u32 node, u32 first, u32 count, int depth)
    {
        math::vec3 lo{FLT_MAX, FLT_MAX, FLT_MAX}, hi{-FLT_MAX, -FLT_MAX, -FLT_MAX};
        math::vec3 clo = lo, chi = hi;
        for (u32 i = first; i < first + count; ++i)
        {
            math::vec3 a, b, c;
            corners(tris_[i], a, b, c);
            lo = vmin(lo, vmin(a, vmin(b, c)));
            hi = vmax(hi, vmax(a, vmax(b, c)));
            const math::vec3 centroid = (a + b + c) / 3.0f;
            clo = vmin(clo, centroid);
            chi = vmax(chi, centroid);
        }
        nodes_[node].min = lo;
        nodes_[node].max = hi;

        const math::vec3 ext = chi - clo;
        const int axis = ext.x > ext.y ? (ext.x > ext.z ? 0 : 2) : (ext.y > ext.z ? 1 : 2);
        if (count <= kLeafSize || depth >= kMaxDepth || ext[axis] <= 0.0f)
        {
            nodes_[node].first = first;
            nodes_[node].count = count;
            return;
        }

        auto centroid = [&](u32 t)
        {
            math::vec3 a, b, c;
            corners(t, a, b, c);
            return a[axis] + b[axis] + c[axis];
        };
        const u32 mid = first + count / 2;
        std::nth_element(tris_.begin() + first, tris_.begin() + mid, tris_.begin() + first + count,
                         [&](u32 x, u32 y) { return centroid(x) < centroid(y); });

        const u32 left = u32(nodes_.size());
        nodes_.emplace_back();
        nodes_.emplace_back();
        nodes_[node].left = left;
        build_node(left, first, mid - first, depth + 1);
        build_node(left + 1, mid, first + count - mid, depth + 1);
    }

    template <typename Fn>
    void TriangleMesh::query(math::vec3 lo, math::vec3 hi, Fn&& fn) const
    {
        if (nodes_.empty())
            return;

        u32 stack[kMaxDepth * 2 + 2];
        int sp = 0;
        stack[sp++] = 0;
        while (sp > 0)
        {
            const Node& n = nodes_[stack[--sp]];
            if (n.max.x < lo.x || n.min.x > hi.x || n.max.y < lo.y || n.min.y > hi.y || n.max.z < lo.z ||
                n.min.z > hi.z)
                continue;

            if (n.count > 0)
            {
                for (u32 i = n.first; i < n.first + n.count; ++i)
                    fn(tris_[i]);
            }
            else
            {
                stack[sp++] = n.left;
                stack[sp++] = n.left + 1;
            }
        }
    }

    std::optional<MeshHit> TriangleMesh::collide_sphere(math::vec3 center, float radius) const
    {
        std::optional<MeshHit> best;
        const math::vec3 r{radius, radius, radius};

        query(center - r, center + r,
              [&](u32 t)
              {
                  math::vec3 a, b, c;
                  corners(t, a, b, c);
                  const math::vec3 n = normals_[t];
                  if (math::dot(n, n) < 0.5f)
                      return;

                  const float above = math::dot(center - a, n);
                  if (above < 0.0f || above >= radius)
                      return;

                  const math::vec3 q = closest_on_triangle(center, a, b, c);
                  const math::vec3 d = q - center;
                  const float dist2 = math::dot(d, d);
                  if (dist2 >= radius * radius)
                      return;

                  const float dist = std::sqrt(dist2);
                  const float depth = radius - dist;
                  if (!best || depth > best->depth)
                      best = MeshHit{q, dist > kEps ? d / dist : -n, depth, t};
              });
        return best;
    }

    std::optional<MeshHit> TriangleMesh::collide_capsule(math::vec3 p0, math::vec3 p1, float radius) const
    {
        if (p0.x == p1.x && p0.y == p1.y && p0.z == p1.z)
            return collide_sphere(p0, radius);

        std::optional<MeshHit> best;
        const math::vec3 r{radius, radius, radius};
        const Segment seg{p0, p1};

        auto consider = [&](const MeshHit& h)
        {
            if (!best || h.depth > best->depth)
                best = h;
        };

        query(vmin(p0, p1) - r, vmax(p0, p1) + r,
              [&](u32 t)
              {
                  math::vec3 a, b, c;
                  corners(t, a, b, c);
                  const math::vec3 n = normals_[t];
                  if (math::dot(n, n) < 0.5f)
                      return;

                  const float s0 = math::dot(p0 - a, n), s1 = math::dot(p1 - a, n);
                  if ((s0 < 0.0f && s1 < 0.0f) || (s0 >= radius && s1 >= radius))
                      return;

                  if ((s0 < 0.0f) != (s1 < 0.0f))
                  {
                      const math::vec3 x = p0 + (p1 - p0) * (s0 / (s0 - s1));
                      const math::vec3 onTri = closest_on_triangle(x, a, b, c);
                      if (math::dot(onTri - x, onTri - x) < kEps * kEps)
                      {
                          consider({x, -n, radius - std::min(s0, s1), t});
                          return;
                      }
                  }

                  math::vec3 bestSeg = p0, bestTri = closest_on_triangle(p0, a, b, c);
                  float bestD2 = math::dot(bestTri - bestSeg, bestTri - bestSeg);

                  auto test = [&](math::vec3 sp, math::vec3 tp)
                  {
                      const float d2 = math::dot(tp - sp, tp - sp);
                      if (d2 < bestD2)
                      {
                          bestD2 = d2;
                          bestSeg = sp;
                          bestTri = tp;
                      }
                  };

                  test(p1, closest_on_triangle(p1, a, b, c));
                  const Segment edges[3] = {{a, b}, {b, c}, {c, a}};
                  for (const Segment& e : edges)
                  {
                      math::vec3 cs, ce;
                      closest_between_segments(seg, e, cs, ce);
                      test(cs, ce);
                  }

                  if (bestD2 >= radius * radius)
                      return;

                  const float dist = std::sqrt(bestD2);
                  consider({bestTri, dist > kEps ? (bestTri - bestSeg) / dist : -n, radius - dist, t});
              });
        return best;
    }

    std::optional<MeshCastHit> TriangleMesh::cast(math::vec3 o, math::vec3 dir, float radius, float maxDist) const
    {
        if (nodes_.empty())
            return std::nullopt;

        std::optional<MeshCastHit> best;
        float bestT = maxDist;
        const math::vec3 pad{radius, radius, radius};

        auto test_triangle = [&](u32 t)
        {
            const math::vec3 n = normals_[t];
            const float dn = math::dot(dir, n);
            if (dn >= 0.0f)
                return;
            math::vec3 a, b, c;
            corners(t, a, b, c);
            const float s0 = math::dot(o - a, n);
            if (s0 < 0.0f || s0 - radius > bestT * -dn)
                return;

            if (radius > 0.0f && s0 < radius)
            {
                const math::vec3 q = closest_on_triangle(o, a, b, c);
                const math::vec3 d = o - q;
                if (math::dot(d, d) < radius * radius)
                {
                    bestT = 0.0f;
                    best = MeshCastHit{0.0f, q, n, t, barycentric(q, a, b, c)};
                    return;
                }
            }

            const float tf = (s0 - radius) / -dn;
            if (tf >= 0.0f && tf <= bestT)
            {
                const math::vec3 contact = o + dir * tf - n * radius;
                const math::vec3 bc = barycentric(contact, a, b, c);
                if (bc.x >= -1e-5f && bc.y >= -1e-5f && bc.z >= -1e-5f)
                {
                    bestT = tf;
                    best = MeshCastHit{tf, contact, n, t, bc};
                    return;
                }
            }

            if (radius <= 0.0f)
                return;

            const Segment edges[3] = {{a, b}, {b, c}, {c, a}};
            for (const Segment& e : edges)
                if (const auto h = ray_capsule(o, dir, bestT, e.p0, e.p1, radius))
                {
                    const math::vec3 center = o + dir * h->t;
                    const math::vec3 contact = closest_on_segment(e, center);
                    bestT = h->t;
                    best = MeshCastHit{h->t, contact, h->normal, t, barycentric(contact, a, b, c)};
                }
        };

        math::vec3 inv{};
        bool parallel[3];
        for (int i = 0; i < 3; ++i)
        {
            parallel[i] = std::abs(dir[i]) < 1e-12f;
            inv[i] = parallel[i] ? 0.0f : 1.0f / dir[i];
        }
        const auto enter = [&](const Node& node, float& t)
        {
            float tmin = 0.0f, tmax = bestT;
            for (int i = 0; i < 3; ++i)
            {
                const float lo = node.min[i] - radius, hi = node.max[i] + radius;
                if (parallel[i])
                {
                    if (o[i] < lo || o[i] > hi)
                        return false;
                    continue;
                }
                const float t0 = (lo - o[i]) * inv[i], t1 = (hi - o[i]) * inv[i];
                tmin = std::max(tmin, std::min(t0, t1));
                tmax = std::min(tmax, std::max(t0, t1));
                if (tmin > tmax)
                    return false;
            }
            t = tmin;
            return true;
        };

        struct Entry
        {
            u32 node;
            float t;
        };
        Entry stack[kMaxDepth * 2 + 2];
        int sp = 0;
        float t = 0.0f;
        if (enter(nodes_[0], t))
            stack[sp++] = {0, t};
        while (sp > 0)
        {
            const Entry top = stack[--sp];
            if (top.t > bestT || (best && bestT <= 0.0f))
                continue;
            const Node& node = nodes_[top.node];
            if (node.count > 0)
            {
                for (u32 i = node.first; i < node.first + node.count; ++i)
                    test_triangle(tris_[i]);
                continue;
            }
            float tl = 0.0f, tr = 0.0f;
            const bool left = enter(nodes_[node.left], tl), right = enter(nodes_[node.left + 1], tr);
            if (left && right)
            {
                const bool leftFirst = tl <= tr;
                stack[sp++] = leftFirst ? Entry{node.left + 1, tr} : Entry{node.left, tl};
                stack[sp++] = leftFirst ? Entry{node.left, tl} : Entry{node.left + 1, tr};
            }
            else if (left)
                stack[sp++] = {node.left, tl};
            else if (right)
                stack[sp++] = {node.left + 1, tr};
        }
        return best;
    }

    MeshId MeshCache::add(std::vector<math::vec3> vertices, std::vector<u32> indices, std::vector<u16> attributes)
    {
        return add(std::make_unique<TriangleMesh>(std::move(vertices), std::move(indices), std::move(attributes)));
    }

    MeshId MeshCache::add(std::unique_ptr<TriangleMesh> mesh)
    {
        if (!free_.empty())
        {
            const MeshId id = free_.back();
            free_.pop_back();
            meshes_[id] = std::move(mesh);
            return id;
        }
        meshes_.push_back(std::move(mesh));
        return MeshId(meshes_.size() - 1);
    }

    void MeshCache::remove(MeshId id)
    {
        if (id >= meshes_.size() || !meshes_[id])
            return;
        meshes_[id].reset();
        free_.push_back(id);
    }
}

namespace graphics
{
    namespace
    {
        float det3(const math::mat4& m)
        {
            const math::vec3 x{m[0].x, m[0].y, m[0].z}, y{m[1].x, m[1].y, m[1].z}, z{m[2].x, m[2].y, m[2].z};
            return math::dot(math::cross(x, y), z);
        }
    }

    std::shared_ptr<const CollisionGeometry> build_collision_geometry(const ModelData& data,
                                                                      std::span<const math::mat4> nodeWorld)
    {
        auto geo = std::make_shared<CollisionGeometry>();

        for (u32 ni = 0; ni < data.nodes.size(); ++ni)
        {
            const NodeData& node = data.nodes[ni];
            if (node.skin >= 0)
                continue;

            const math::mat4& m = nodeWorld[ni];
            const bool mirrored = det3(m) < 0.0f;

            for (u32 mi : node.meshes)
            {
                const MeshData& mesh = data.meshes[mi];
                const u32 base = u32(geo->positions.size());

                for (const math::vec3& p : mesh.positions)
                    geo->positions.push_back(math::transform_point(m, p));
                const math::vec3 ax{m[0].x, m[0].y, m[0].z}, ay{m[1].x, m[1].y, m[1].z}, az{m[2].x, m[2].y, m[2].z};
                const math::vec3 cx = math::cross(ay, az), cy = math::cross(az, ax), cz = math::cross(ax, ay);
                const bool hasNormals = mesh.normals.size() == mesh.positions.size();
                for (size_t i = 0; i < mesh.positions.size(); ++i)
                {
                    math::vec3 n{};
                    if (hasNormals)
                    {
                        const math::vec3& v = mesh.normals[i];
                        n = cx * v.x + cy * v.y + cz * v.z;
                        if (const float len = math::length(n); len > 0.0f)
                            n = n * ((mirrored ? -1.0f : 1.0f) / len);
                    }
                    geo->normals.push_back(n);
                }

                for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3)
                {
                    const u32 a = base + mesh.indices[i], b = base + mesh.indices[i + 1],
                              c = base + mesh.indices[i + 2];
                    geo->indices.push_back(a);
                    geo->indices.push_back(mirrored ? c : b);
                    geo->indices.push_back(mirrored ? b : c);
                }

                const auto& paint = graphics::paint_uvs(mesh);
                const bool hasUv = paint.size() == mesh.positions.size();
                for (size_t i = 0; i < mesh.positions.size(); ++i)
                    geo->uv1.push_back(hasUv ? paint[i] : math::vec2{-1.0f, -1.0f});
                u8 wall = 0;
                if (mesh.material < data.materials.size())
                    if (const auto it = data.materials[mesh.material].params.find("wall_paintable");
                        it != data.materials[mesh.material].params.end())
                        if (const int* v = std::get_if<int>(&it->second))
                            wall = *v != 0;
                geo->wallPaintable.insert(geo->wallPaintable.end(), mesh.positions.size(), wall);
            }
        }
        return geo;
    }
}
