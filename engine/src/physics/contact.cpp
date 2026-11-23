#include "physics/contact.hpp"

#include "physics/world.hpp"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace physics
{
    namespace
    {
        auto order(const CollisionEvent& e) { return std::tie(e.a.index, e.b.index, e.phase); }
    }

    CollisionEvent CollisionEvent::flipped() const
    {
        CollisionEvent e = *this;
        std::swap(e.a, e.b);
        std::swap(e.layerA, e.layerB);
        e.normal = -e.normal;
        return e;
    }

    EntityPairKey EntityPairKey::make(ecs::Entity x, ecs::Entity y)
    {
        return x.index < y.index ? EntityPairKey{x, y} : EntityPairKey{y, x};
    }

    size_t EntityPairKeyHash::operator()(const EntityPairKey& k) const noexcept
    {
        const std::uint64_t idx = (std::uint64_t(k.a.index) << 32 | k.b.index) * 0x9E3779B97F4A7C15ull;
        const std::uint64_t gen = (std::uint64_t(k.a.generation) << 32 | k.b.generation) * 0xC2B2AE3D27D4EB4Full;
        return size_t(idx ^ (gen >> 1));
    }

    void ContactTracker::beginStep()
    {
        std::swap(prev_, curr_);
        curr_.clear();
    }

    void ContactTracker::report(CollisionEvent ev)
    {
        if (ev.a.index > ev.b.index)
            ev = ev.flipped();
        curr_[{ev.a, ev.b}] = ev;
    }

    void ContactTracker::endStep(std::vector<CollisionEvent>& out)
    {
        const size_t start = out.size();
        for (auto& [key, ev] : curr_)
        {
            auto e = ev;
            e.phase = prev_.contains(key) ? ContactPhase::Stay : ContactPhase::Begin;
            out.push_back(e);
        }
        for (auto& [key, ev] : prev_)
        {
            if (!curr_.contains(key))
            {
                auto e = ev;
                e.phase = ContactPhase::End;
                out.push_back(e);
            }
        }

        std::sort(out.begin() + start, out.end(), [](auto& x, auto& y) { return order(x) < order(y); });
    }

    void ContactTracker::forget(ecs::Entity e, std::vector<CollisionEvent>& out)
    {
        auto touches = [&](const auto& kv) { return kv.first.a == e || kv.first.b == e; };
        std::erase_if(curr_,
                      [&](const auto& kv)
                      {
                          if (!touches(kv))
                              return false;
                          auto ev = kv.second;
                          ev.phase = ContactPhase::End;
                          out.push_back(ev);
                          return true;
                      });
        std::erase_if(prev_, touches);
    }

    void CollisionEvents::subscribe(u32 layerA, u32 layerB, Handler h)
    {
        subs_.push_back({layerA, layerB, std::move(h)});
    }

    void CollisionEvents::dispatch(const std::vector<CollisionEvent>& events) const
    {
        for (const auto& ev : events)
            for (const auto& s : subs_)
            {
                if ((s.a & ev.layerA) && (s.b & ev.layerB))
                    s.fn(ev);
                else if ((s.a & ev.layerB) && (s.b & ev.layerA))
                    s.fn(ev.flipped());
            }
    }
}
