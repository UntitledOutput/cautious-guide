#include "ecs/world.hpp"

#include <string>

ecs::Entity ecs::World::create()
{
    if (freeList.size() > 0)
    {
        auto idx = freeList.back();
        freeList.pop_back();
        return {idx, generations[idx], serial};
    }
    const u32 idx = u32(generations.size());
    generations.push_back(0);
    return {idx, 0, serial};
}

ecs::Entity ecs::World::create(std::string name)
{
    const Entity e = create();
    add<Name>(e, Name{std::move(name)});
    return e;
}

bool ecs::World::alive(Entity e) const
{
    return e.world == serial && e.index < generations.size() && generations[e.index] == e.generation;
}

void ecs::World::destroy(Entity e)
{
    if (!alive(e))
        return;

    for (auto& pool : pools)
        if (pool)
            pool->remove(e);

    ++generations[e.index];
    freeList.push_back(e.index);
}

ecs::World::~World()
{
    for (auto& pool : pools)
        if (pool)
            pool->clear();
}
