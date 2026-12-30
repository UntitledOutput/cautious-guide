#pragma once

#include "core/types.hpp"

namespace prof
{
    struct MemoryUse
    {
        u64 used = 0;  // bytes
        u64 limit = 0; // 0 when the system sets none
    };

    MemoryUse memory_use();
}
