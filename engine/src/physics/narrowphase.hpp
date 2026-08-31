#pragma once

#include "physics/contact.hpp"
#include "physics/mesh.hpp"
#include "physics/world.hpp"

#include <optional>

namespace physics
{

    struct ShapeView
    {
        math::vec3 center;
        const Collider* c;
        const TriangleMesh* mesh = nullptr;
    };

    using NarrowFn = std::optional<ContactManifold> (*)(const ShapeView&, const ShapeView&);

    NarrowFn narrow_fn(ShapeType a, ShapeType b);
}
