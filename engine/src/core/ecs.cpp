#include "core/ecs.hpp"

ecs::Entity ecs::World::create()
{
    if (freeList.size() > 0)
    {
        var idx = freeList.back();
        freeList.pop_back();
        return {idx, generations[idx], serial};
    }
    const u32 idx = u32(generations.size());
    generations.push_back(0);
    Entity e = {idx, 0, serial};

    add<Name>(e, Name{"Entity " + std::to_string(idx)});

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
