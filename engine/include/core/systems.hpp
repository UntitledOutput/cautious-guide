#pragma once

#include "core/types.hpp"

#include <functional>
#include <string>
#include <vector>

class Engine;

namespace core
{
    enum class Phase
    {
        FixedUpdate,
        Update,
        Render
    };

    namespace order
    {
        constexpr int gameplay = 0;
        constexpr int physics = 100;
        constexpr int fx = 200;
        constexpr int paint = 300;
        constexpr int audio = 350;
        constexpr int net = 400;
    }

    class SystemRegistry
    {
    public:
        using SystemFn = std::function<void(Engine&, float)>;

        u32 add(Phase phase, int order, std::string name, SystemFn fn, bool persistent = false);
        void remove(u32 id);
        void run(Phase phase, Engine& engine, float dt);
        void clear_transient();

        struct Entry
        {
            u32 id = 0;
            Phase phase = Phase::Update;
            int order = 0;
            std::string name;
            SystemFn fn;
            bool persistent = false;
            bool removed = false;
        };

        const std::vector<Entry>& entries() const { return list; }

    private:
        void insert(Entry entry);
        void apply_pending();

        std::vector<Entry> list;
        std::vector<Entry> pending;
        bool running = false;
        u32 nextId = 1;
    };
}
