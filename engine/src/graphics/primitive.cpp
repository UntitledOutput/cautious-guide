#include "graphics/primitive.hpp"

#include "core/engine.hpp"
#include "graphics/primitive_data.hpp"

#include <array>

namespace
{
    struct PrimitiveEntry
    {
        PrimitiveType type;
        const char* key;
    };

    constexpr std::array<PrimitiveEntry, 6> primitives = {{
        {Cube, "prim::cube"},
        {Capsule, "prim::capsule"},
        {Cylinder, "prim::cylinder"},
        {Plane, "prim::plane"},
        {Sphere, "prim::sphere"},
        {Torus, "prim::torus"},
    }};

    const char* primitive_key(PrimitiveType type)
    {
        for (const auto& p : primitives)
            if (p.type == type)
                return p.key;
        return nullptr;
    }
}

void setup_primitives(Engine& engine)
{
    for (const auto& p : primitives)
        engine.models().load(p.key, primitive_glb(p.type), ".glb");
}

graphics::ModelHandle get_primitive(PrimitiveType primitive, Engine& engine)
{
    const char* key = primitive_key(primitive);
    return key ? engine.models().find(key) : graphics::invalid_model;
}

graphics::MeshHandle get_primitive_mesh(PrimitiveType primitive, Engine& engine)
{
    auto model = get_primitive(primitive, engine);
    return model != graphics::invalid_model ? engine.models().get(model).parts[0].mesh : graphics::invalid_handle;
}
