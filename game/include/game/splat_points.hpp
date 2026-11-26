#pragma once
#include "core/types.hpp"
#include "ecs/entity.hpp"
#include "math/vector.hpp"

#include <cstdint>

#include <unordered_map>

class SplatPointTracker
{
public:
    void reset(float cellSize, float pointsPerArea);
    void paint(ecs::Entity owner, int team, math::vec3 position, math::vec3 normal, float radius);
    int points(ecs::Entity owner) const;
    void add_bonus(ecs::Entity owner, int amount);

    float cellSize = 2.0f;
    float pointsPerArea = 0.01f;

private:
    static std::uint64_t key(int x, int y, int z);

    std::unordered_map<std::uint64_t, u8> cells;
    std::unordered_map<std::uint64_t, float> scores;
};
