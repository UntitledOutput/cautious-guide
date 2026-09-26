#include "input/action_map.hpp"

#include "input/input.hpp"

#include <SDL.h>

#include <string>
#include <string_view>
#include <utility>

using namespace input;

namespace
{
    float sample(const Input& in, const Binding& b)
    {
        switch (b.source)
        {
            case Binding::Source::Key:
                return in.key_down(b.code) ? 1.0f : 0.0f;
            case Binding::Source::MouseButton:
                return in.mouse_down(u8(b.code)) ? 1.0f : 0.0f;
            case Binding::Source::PadButton:
                return in.pad_down(u8(b.code)) ? 1.0f : 0.0f;
            case Binding::Source::PadAxis:
                return in.pad_axis(u8(b.code));
        }
        return 0.0f;
    }
}

ActionId ActionMap::add(std::string name, ActionKind kind)
{
    actions.push_back({std::move(name), kind});
    return ActionId(actions.size() - 1);
}

void ActionMap::update(const Input& in)
{
    for (Entry& a : actions)
    {
        math::vec2 v = std::exchange(a.injected, {});
        for (const Binding& b : a.bindings)
            (b.component == 0 ? v.x : v.y) += sample(in, b) * b.scale;

        if (a.kind == ActionKind::Axis2D && length(v) > 1.0f)
            v = normalize(v);

        const bool wasDown = a.down;
        a.value = v;
        a.down = std::abs(v.x) > 0.5f || std::abs(v.y) > 0.5f;
        a.fresh = a.down && !wasDown;
        a.latched = a.latched || a.fresh;
    }
}

void ActionMap::end_tick()
{
    ticking = false;
    for (Entry& a : actions)
        a.latched = false;
}

ActionId ActionMap::find(std::string_view name) const
{
    for (u16 i = 0; i < actions.size(); ++i)
        if (actions[i].name == name)
            return i;
    return invalid_action;
}

void ActionMap::bind(ActionId id, Binding b) { actions[id].bindings.push_back(b); }

void ActionMap::inject(ActionId id, math::vec2 value)
{
    if (id < actions.size())
        actions[id].injected = value;
}

void ActionMap::clear_bindings(ActionId id) { actions[id].bindings.clear(); }
