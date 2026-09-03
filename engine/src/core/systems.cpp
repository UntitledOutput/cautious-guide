#include "core/systems.hpp"

#include "core/profiler.hpp"

#include <algorithm>

namespace core
{
    u32 SystemRegistry::add(Phase phase, int order, std::string name, SystemFn fn, bool persistent)
    {
        Entry entry{nextId++, phase, order, std::move(name), std::move(fn), persistent, false};
        const u32 id = entry.id;
        if (running)
            pending.push_back(std::move(entry));
        else
            insert(std::move(entry));
        return id;
    }

    void SystemRegistry::remove(u32 id)
    {
        for (Entry& e : list)
            if (e.id == id)
                e.removed = true;
        std::erase_if(pending, [id](const Entry& e) { return e.id == id; });
        if (!running)
            std::erase_if(list, [](const Entry& e) { return e.removed; });
    }

    void SystemRegistry::run(Phase phase, Engine& engine, float dt)
    {
        running = true;
        for (size_t i = 0; i < list.size(); ++i)
        {
            Entry& e = list[i];
            if (e.phase == phase && !e.removed && e.fn)
            {
                prof::Scope scope(e.name);
                e.fn(engine, dt);
            }
        }
        running = false;
        apply_pending();
    }

    void SystemRegistry::clear_transient()
    {
        for (Entry& e : list)
            if (!e.persistent)
                e.removed = true;
        std::erase_if(pending, [](const Entry& e) { return !e.persistent; });
        if (!running)
            apply_pending();
    }

    void SystemRegistry::insert(Entry entry)
    {
        const auto at = std::upper_bound(list.begin(), list.end(), entry,
                                         [](const Entry& a, const Entry& b)
                                         {
                                             if (a.phase != b.phase)
                                                 return int(a.phase) < int(b.phase);
                                             return a.order < b.order;
                                         });
        list.insert(at, std::move(entry));
    }

    void SystemRegistry::apply_pending()
    {
        std::erase_if(list, [](const Entry& e) { return e.removed; });
        std::vector<Entry> queued = std::move(pending);
        pending.clear();
        for (Entry& e : queued)
            insert(std::move(e));
    }
}
