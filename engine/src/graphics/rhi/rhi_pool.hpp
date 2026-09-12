#pragma once

#include "graphics/rhi/rhi_types.hpp"

#include <stdexcept>
#include <utility>
#include <vector>

namespace graphics::rhi
{
    template <class T, class IdT>
    class Pool
    {
    public:
        IdT add(T&& value)
        {
            u32 index;
            if (!freeList.empty())
            {
                index = freeList.back();
                freeList.pop_back();
                slots[index].value = std::move(value);
                slots[index].alive = true;
            }
            else
            {
                index = u32(slots.size());
                slots.push_back({std::move(value), 1, true});
            }
            return IdT{index, slots[index].generation};
        }

        T* get(IdT id)
        {
            if (!id || id.index >= slots.size())
                return nullptr;
            Slot& s = slots[id.index];
            return s.alive && s.generation == id.generation ? &s.value : nullptr;
        }

        T& at(IdT id)
        {
            T* v = get(id);
            if (!v)
                throw std::runtime_error("[rhi] stale or invalid resource id");
            return *v;
        }

        bool remove(IdT id, T& out)
        {
            T* v = get(id);
            if (!v)
                return false;
            out = std::move(*v);
            Slot& s = slots[id.index];
            s.value = T{};
            s.alive = false;
            ++s.generation;
            freeList.push_back(id.index);
            return true;
        }

        template <class F>
        void each(F&& f)
        {
            for (Slot& s : slots)
                if (s.alive)
                    f(s.value);
        }

    private:
        struct Slot
        {
            T value{};
            u32 generation = 1;
            bool alive = false;
        };

        std::vector<Slot> slots;
        std::vector<u32> freeList;
    };
}
