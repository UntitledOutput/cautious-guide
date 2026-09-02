#pragma once

#include "ecs/entity.hpp"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace ecs
{
    class IPool
    {
    public:
        virtual ~IPool() = default;
        virtual void remove(Entity e) = 0;
        virtual bool contains(Entity e) const = 0;
        virtual size_t size() const = 0;
        virtual std::span<const Entity> entities() const = 0;
        virtual void clear() = 0;
    };

    template <typename T>
    class Pool final : public IPool
    {
    public:
        Pool() = default;
        Pool(const Pool&) = delete;
        Pool& operator=(const Pool&) = delete;

        ~Pool() override { clear(); }

        std::function<void(Entity, T&)> onRemove;

        template <typename... Args>
        T& emplace(Entity e, Args&&... args)
        {
            if (contains(e))
            {
                T fresh(std::forward<Args>(args)...);
                T& slot = data[sparse[e.index]];
                if (onRemove)
                    onRemove(e, slot);
                return slot = std::move(fresh);
            }

            sparse.resize(std::max(sparse.size(), size_t(e.index + 1)), none);
            sparse[e.index] = u32(dense.size());
            dense.push_back(e);

            return data.emplace_back(std::forward<Args>(args)...);
        }

        bool contains(Entity e) const override
        {
            return e.index < sparse.size() && sparse[e.index] != none && dense[sparse[e.index]] == e;
        }

        T& get(Entity e)
        {
            assert(contains(e));
            return data[sparse[e.index]];
        }

        T* try_get(Entity e) { return contains(e) ? &get(e) : nullptr; }

        void remove(Entity e) override
        {
            if (!contains(e))
                return;

            const u32 slot = sparse[e.index];
            if (onRemove)
                onRemove(e, data[slot]);
            const u32 last = u32(dense.size() - 1);
            if (slot != last)
            {
                dense[slot] = dense[last];
                data[slot] = std::move(data[last]);
                sparse[dense[slot].index] = slot;
            }
            dense.pop_back();
            data.pop_back();
            sparse[e.index] = none;
        }

        void clear() override
        {
            if (onRemove)
                for (size_t i = 0; i < dense.size(); ++i)
                    onRemove(dense[i], data[i]);
            sparse.clear();
            dense.clear();
            data.clear();
        }

        size_t size() const override { return dense.size(); }

        std::span<const Entity> entities() const override { return dense; }

        std::span<T> components() { return data; }

    private:
        static constexpr u32 none = UINT32_MAX;

        std::vector<u32> sparse;
        std::vector<Entity> dense;
        std::vector<T> data;
    };
}
