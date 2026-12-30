#include "graphics/dk/dk_memory.hpp"

#include <algorithm>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>

namespace graphics::dk
{
    Heap::~Heap()
    {
        for (Block& block : blocks)
            dkMemBlockDestroy(block.memory);
    }

    bool Heap::take(Block& block, u32 size, u32 alignment, Allocation& out)
    {
        for (auto gap = block.gaps.begin(); gap != block.gaps.end(); ++gap)
        {
            const u32 begin = gap->first, end = gap->first + gap->second;
            const u64 start = align_up(begin, alignment);
            if (start + size > end)
                continue;

            block.gaps.erase(gap);
            if (start > begin)
                block.gaps[begin] = u32(start) - begin;
            if (start + size < end)
                block.gaps[u32(start) + size] = end - u32(start) - size;

            out.block = block.memory;
            out.offset = u32(start);
            out.size = size;
            if (void* cpu = dkMemBlockGetCpuAddr(block.memory))
                out.cpu = static_cast<byte*>(cpu) + start;
            out.gpu = dkMemBlockGetGpuAddr(block.memory) + start;
            return true;
        }
        return false;
    }

    Allocation Heap::allocate(u64 size, u32 alignment)
    {
        // keeps the gaps from turning into dust
        size = align_up(std::max<u64>(size, 1), 64);
        alignment = std::max<u32>(alignment, 64);

        Allocation out;
        for (Block& block : blocks)
            if (take(block, u32(size), alignment, out))
                return out;

        const u64 bytes = align_up(std::max<u64>(size + reservedTail, blockSize), DK_MEMBLOCK_ALIGNMENT);
        if (bytes > UINT32_MAX)
            throw std::runtime_error("[deko3d] an allocation of " + std::to_string(size) + " bytes is too big");

        DkMemBlockMaker maker;
        dkMemBlockMakerDefaults(&maker, device, u32(bytes));
        maker.flags = flags;
        Block block;
        block.memory = dkMemBlockCreate(&maker);
        if (!block.memory)
            throw std::runtime_error("[deko3d] out of memory after " + std::to_string(total >> 20) + " MB");

        total += bytes;
        block.usable = u32(bytes) - reservedTail;
        block.gaps[0] = block.usable;
        blocks.push_back(std::move(block));
        if (!take(blocks.back(), u32(size), alignment, out))
            throw std::runtime_error("[deko3d] an allocation didn't fit its own block");
        return out;
    }

    void Heap::free(const Allocation& allocation)
    {
        const auto block =
            std::find_if(blocks.begin(), blocks.end(), [&](const Block& b) { return b.memory == allocation.block; });
        if (block == blocks.end())
            return;

        auto gap = block->gaps.emplace(allocation.offset, allocation.size).first;

        // join with the gap after and then the one before
        if (const auto next = std::next(gap); next != block->gaps.end() && gap->first + gap->second == next->first)
        {
            gap->second += next->second;
            block->gaps.erase(next);
        }
        if (gap != block->gaps.begin())
            if (const auto previous = std::prev(gap); previous->first + previous->second == gap->first)
            {
                previous->second += gap->second;
                block->gaps.erase(gap);
                gap = previous;
            }

        // keep one block around so loading and unloading doesnt thrash
        if (gap->second == block->usable && blocks.size() > 1)
        {
            total -= dkMemBlockGetSize(block->memory);
            dkMemBlockDestroy(block->memory);
            blocks.erase(block);
        }
    }
}
