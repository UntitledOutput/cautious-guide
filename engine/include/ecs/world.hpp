#pragma once

#include "ecs/entity.hpp"
#include "ecs/pool.hpp"
#include "ecs/view.hpp"

#include <functional>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace ecs
{
    class World
    {
    public:
        World() = default;
        ~World();
        World(const World&) = delete;
        World& operator=(const World&) = delete;

        Entity create();
        Entity create(std::string name);

        void destroy(Entity e);
        bool alive(Entity e) const;

        template <typename T, typename... Args>
        T& add(Entity e, Args&&... args)
        {
            return pool<T>().emplace(e, std::forward<Args>(args)...);
        }

        template <typename T>
        void remove(Entity e)
        {
            pool<T>().remove(e);
        }

        template <typename T>
        bool contains(Entity e)
        {
            return pool<T>().contains(e);
        }

        template <typename T>
        T& get(Entity e)
        {
            return pool<T>().get(e);
        }

        template <typename T>
        T* try_get(Entity e)
        {
            return pool<T>().try_get(e);
        }

        size_t alive_count() const { return generations.size() - freeList.size(); }

        template <typename Fn>
        void each_alive(Fn&& fn) const
        {
            if (freeList.empty())
            {
                for (u32 i = 0; i < generations.size(); ++i)
                    fn(Entity{i, generations[i], serial});
                return;
            }
            std::vector<bool> dead(generations.size(), false);
            for (u32 i : freeList)
                dead[i] = true;
            for (u32 i = 0; i < generations.size(); ++i)
                if (!dead[i])
                    fn(Entity{i, generations[i], serial});
        }

        template <typename T>
        void on_remove(std::function<void(Entity, T&)> fn)
        {
            pool<T>().onRemove = std::move(fn);
        }

        template <typename... Ts>
        View<Ts...> view()
        {
            return View<Ts...>(&pool<Ts>()...);
        }

    private:
        template <typename T>
        Pool<T>& pool()
        {
            const u32 id = type_id<std::remove_cvref_t<T>>();
            if (id >= pools.size())
                pools.resize(id + 1);
            if (!pools[id])
                pools[id] = std::make_unique<Pool<std::remove_cvref_t<T>>>();
            return static_cast<Pool<std::remove_cvref_t<T>>&>(*pools[id]);
        }

        static u32 next_serial()
        {
            static u32 n = 0;
            return ++n;
        }

        u32 serial = next_serial();

        std::vector<u32> generations;
        std::vector<u32> freeList;
        std::vector<std::unique_ptr<IPool>> pools;
    };
}
