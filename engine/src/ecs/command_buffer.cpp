#include "ecs/command_buffer.hpp"

#include "ecs/world.hpp"
#include "scene/hierarchy.hpp"

void ecs::CommandBuffer::apply(ecs::World& world)
{
    for (ecs::Entity e : toDestroy)
        scene::destroy_recursive(world, e);
    toDestroy.clear();
}
