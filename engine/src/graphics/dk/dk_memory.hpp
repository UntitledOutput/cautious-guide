#pragma once

#include "core/types.hpp"

#include <deko3d.h>
#include <map>
#include <memory>
#include <vector>

namespace graphics::dk
{
    constexpr u64 align_up(u64 value, u64 alignment) { return (value + alignment - 1) / alignment * alignment; }

    struct Allocation
    {
        DkMemBlock block = nullptr;
        u32 offset = 0;
        u32 size = 0;
        byte* cpu = nullptr;
        DkGpuAddr gpu = DK_GPU_ADDR_INVALID;

        explicit operator bool() const { return block != nullptr; }
    };

    // hands out pieces of big memory blocks since every block costs a page and a system call
    class Heap
    {
    public:
        Heap(DkDevice device, u32 flags, u32 blockSize, u32 reservedTail = 0)
            : device(device)
            , flags(flags)
            , blockSize(blockSize)
            , reservedTail(reservedTail)
        {
        }

        ~Heap();

        Heap(const Heap&) = delete;
        Heap& operator=(const Heap&) = delete;

        Allocation allocate(u64 size, u32 alignment);
        void free(const Allocation& allocation);

        u64 reserved() const { return total; }

    private:
        struct Block
        {
            DkMemBlock memory = nullptr;
            u32 usable = 0;
            std::map<u32, u32> gaps; // offset to size
        };

        static bool take(Block& block, u32 size, u32 alignment, Allocation& out);

        DkDevice device;
        u32 flags;
        u32 blockSize;
        u32 reservedTail; // bytes at the end of each block that cant be used
        u64 total = 0;
        std::vector<Block> blocks;
    };
}
