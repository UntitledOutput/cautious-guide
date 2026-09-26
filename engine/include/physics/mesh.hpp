#pragma once
#include "core/types.hpp"
#include "math/vector.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace physics
{
    using MeshId = u32;
    constexpr MeshId invalid_mesh = UINT32_MAX;

    struct MeshHit
    {
        math::vec3 point, normal;
        float depth;
        u32 triangle;
    };

    struct MeshCastHit
    {
        float t;
        math::vec3 point, normal;
        u32 triangle;
        math::vec3 barycentric;
    };

    class TriangleMesh
    {
    public:
        TriangleMesh(std::vector<math::vec3> vertices, std::vector<u32> indices, std::vector<u16> attributes = {});

        u32 triangle_count() const { return u32(indices_.size() / 3); }

        u64 content_hash() const;

        u16 attribute(u32 tri) const { return tri < attributes_.size() ? attributes_[tri] : u16(0); }

        math::vec3 bounds_min() const { return nodes_.empty() ? math::vec3{} : nodes_[0].min; }

        math::vec3 bounds_max() const { return nodes_.empty() ? math::vec3{} : nodes_[0].max; }

        void triangle_indices(u32 tri, u32& a, u32& b, u32& c) const
        {
            a = indices_[tri * 3 + 0];
            b = indices_[tri * 3 + 1];
            c = indices_[tri * 3 + 2];
        }

        std::optional<MeshHit> collide_sphere(math::vec3 center, float radius) const;
        std::optional<MeshHit> collide_capsule(math::vec3 p0, math::vec3 p1, float radius) const;

        std::optional<MeshCastHit> cast(math::vec3 origin, math::vec3 dir, float radius, float maxDist) const;

    private:
        struct Node
        {
            math::vec3 min, max;
            u32 left = 0;
            u32 first = 0;
            u32 count = 0;
        };

        void build_node(u32 node, u32 first, u32 count, int depth);

        template <typename Fn>
        void query(math::vec3 lo, math::vec3 hi, Fn&& fn) const;

        void corners(u32 tri, math::vec3& a, math::vec3& b, math::vec3& c) const;

        std::vector<math::vec3> vertices_;
        std::vector<u32> indices_;
        std::vector<u16> attributes_;
        std::vector<Node> nodes_;
        std::vector<u32> tris_;
        std::vector<math::vec3> normals_;
    };

    bool mesh_near(const TriangleMesh& mesh, math::vec3 at, math::vec3 center, math::vec3 extent);

    class MeshCache
    {
    public:
        MeshId add(std::unique_ptr<TriangleMesh> mesh);
        MeshId add(std::vector<math::vec3> vertices, std::vector<u32> indices, std::vector<u16> attributes = {});

        void remove(MeshId id);

        const TriangleMesh* get(MeshId id) const { return id < meshes_.size() ? meshes_[id].get() : nullptr; }

        size_t size() const { return meshes_.size() - free_.size(); }

    private:
        std::vector<std::unique_ptr<TriangleMesh>> meshes_;
        std::vector<MeshId> free_;
    };
}
