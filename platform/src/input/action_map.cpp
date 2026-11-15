#include "input/action_map.hpp"

#include "input/input.hpp"

#include <SDL.h>

#include <algorithm>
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

math::vec2 input::cut_dead_zone(math::vec2 stick, float length)
{
    const float pushed = math::length(stick);
    if (pushed <= length)
        return {};
    return stick * ((std::min(pushed, 1.0f) - length) / ((1.0f - length) * pushed));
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
        math::vec2 stick{};
        for (const Binding& b : a.bindings)
        {
            const bool whole = a.deadZone > 0.0f && b.source == Binding::Source::PadAxis;
            math::vec2& sum = whole ? stick : v;
            (b.component == 0 ? sum.x : sum.y) += (whole ? in.pad_axis_raw(u8(b.code)) : sample(in, b)) * b.scale;
        }
        if (a.deadZone > 0.0f)
            v += cut_dead_zone(stick, a.deadZone);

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

void ActionMap::set_dead_zone(ActionId id, float length) { actions[id].deadZone = length; }

void ActionMap::clear_bindings(ActionId id) { actions[id].bindings.clear(); }
