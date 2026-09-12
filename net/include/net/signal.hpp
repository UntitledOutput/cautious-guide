#pragma once
#include "core/types.hpp"

#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace net
{
    class Subscription
    {
    public:
        Subscription() = default;
        explicit Subscription(std::function<void()> unsubscribe) : unsubscribe(std::move(unsubscribe)) {}
        ~Subscription() { reset(); }

        Subscription(Subscription&& other) noexcept : unsubscribe(std::exchange(other.unsubscribe, {})) {}

        Subscription& operator=(Subscription&& other) noexcept
        {
            if (this != &other)
            {
                reset();
                unsubscribe = std::exchange(other.unsubscribe, {});
            }
            return *this;
        }

        Subscription(const Subscription&) = delete;
        Subscription& operator=(const Subscription&) = delete;

        void reset()
        {
            if (auto fn = std::exchange(unsubscribe, {}))
                fn();
        }

        explicit operator bool() const { return bool(unsubscribe); }

    private:
        std::function<void()> unsubscribe;
    };

    template <typename... Args>
    class Signal
    {
    public:
        Signal() = default;
        Signal(const Signal&) = delete;
        Signal& operator=(const Signal&) = delete;

        [[nodiscard]] Subscription subscribe(std::function<void(Args...)> fn)
        {
            const u32 id = state->nextId++;
            state->entries.push_back({id, std::move(fn), false});
            return Subscription(
                [weak = std::weak_ptr<State>(state), id]
                {
                    if (auto s = weak.lock())
                        s->remove(id);
                });
        }

        void emit(Args... args)
        {
            const std::shared_ptr<State> s = state;
            ++s->depth;
            const size_t count = s->entries.size();
            for (size_t i = 0; i < count; ++i)
            {
                if (s->entries[i].removed)
                    continue;
                auto fn = s->entries[i].fn;
                fn(args...);
            }
            if (--s->depth == 0)
                s->compact();
        }

        size_t size() const { return state->entries.size(); }

    private:
        struct Entry
        {
            u32 id = 0;
            std::function<void(Args...)> fn;
            bool removed = false;
        };

        struct State
        {
            std::vector<Entry> entries;
            u32 nextId = 1;
            int depth = 0;

            void remove(u32 id)
            {
                for (Entry& e : entries)
                    if (e.id == id)
                        e.removed = true;
                if (depth == 0)
                    compact();
            }

            void compact()
            {
                std::erase_if(entries, [](const Entry& e) { return e.removed; });
            }
        };

        std::shared_ptr<State> state = std::make_shared<State>();
    };
}
