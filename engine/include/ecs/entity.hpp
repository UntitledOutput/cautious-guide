#pragma once

#include "core/types.hpp"

#include <cstdint>
#include <string>

namespace ecs
{
    struct Entity
    {
        u32 index = UINT32_MAX;
        u32 generation = 0;
        u32 world = 0;
        bool operator==(const Entity&) const = default;
    };

    struct Name
    {
        std::string value;
    };

    constexpr Entity null_entity{};

    namespace detail
    {
        inline u32 next_type_id()
        {
            static u32 next = 0;
            return next++;
        }
    }

    template <typename T>
    u32 type_id()
    {
        static const u32 id = detail::next_type_id();
        return id;
    }
}
