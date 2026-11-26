#include "game/splat_points.hpp"

#include <algorithm>
#include <cmath>

namespace
{
    std::uint64_t entity_key(ecs::Entity e) { return (std::uint64_t(e.generation) << 32) | std::uint64_t(e.index); }
}

std::uint64_t SplatPointTracker::key(int x, int y, int z)
{
    const auto part = [](int v) { return std::uint64_t(u32(v + (1 << 20)) & 0x1FFFFFu); };
    return (part(x) << 42) | (part(y) << 21) | part(z);
}

void SplatPointTracker::reset(float cellSize_, float pointsPerArea_)
{
    cellSize = std::max(0.25f, cellSize_);
    pointsPerArea = std::max(0.0f, pointsPerArea_);
    cells.clear();
    scores.clear();
}

void SplatPointTracker::paint(ecs::Entity owner, int team, math::vec3 position, math::vec3 normal, float radius)
{
    if (radius <= 0.0f || team < 0)
        return;
    const float len = std::sqrt(normal.x * normal.x + normal.y * normal.y + normal.z * normal.z);
    const math::vec3 n = len > 1e-4f ? math::vec3{normal.x / len, normal.y / len, normal.z / len} : math::vec3{0, 1, 0};
    const float inv = 1.0f / cellSize;
    const int reach = int(std::ceil(radius * inv));
    const int cx = int(std::floor(position.x * inv));
    const int cy = int(std::floor(position.y * inv));
    const int cz = int(std::floor(position.z * inv));
    const float r2 = radius * radius;
    const float slab = cellSize * 0.75f;
    const u8 mark = u8(team + 1);

    int gained = 0;
    for (int x = cx - reach; x <= cx + reach; ++x)
        for (int y = cy - reach; y <= cy + reach; ++y)
            for (int z = cz - reach; z <= cz + reach; ++z)
            {
                const math::vec3 d{(float(x) + 0.5f) * cellSize - position.x, (float(y) + 0.5f) * cellSize - position.y,
                                   (float(z) + 0.5f) * cellSize - position.z};
                const float along = d.x * n.x + d.y * n.y + d.z * n.z;
                if (std::abs(along) > slab)
                    continue;
                if (d.x * d.x + d.y * d.y + d.z * d.z - along * along > r2)
                    continue;
                u8& cell = cells[key(x, y, z)];
                if (cell == mark)
                    continue;
                cell = mark;
                ++gained;
            }
    if (gained > 0 && owner != ecs::null_entity)
        scores[entity_key(owner)] += float(gained) * cellSize * cellSize * pointsPerArea;
}

int SplatPointTracker::points(ecs::Entity owner) const
{
    const auto it = scores.find(entity_key(owner));
    return it == scores.end() ? 0 : int(it->second);
}

void SplatPointTracker::add_bonus(ecs::Entity owner, int amount)
{
    if (owner != ecs::null_entity)
        scores[entity_key(owner)] += float(amount);
}
