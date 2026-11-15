#pragma once

#include "core/types.hpp"
#include "math/vector.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace input
{
    class Input;

    using ActionId = u16;

    constexpr ActionId invalid_action = 0xFFFF;

    enum class ActionKind : u8
    {
        Button,
        Axis,
        Axis2D
    };

    struct Binding
    {
        enum class Source : u8
        {
            Key,
            MouseButton,
            PadButton,
            PadAxis
        } source;
        u16 code;
        float scale = 1.0f;
        u8 component = 0;
    };

    math::vec2 cut_dead_zone(math::vec2 stick, float length);

    class ActionMap
    {
    public:
        ActionId add(std::string name, ActionKind kind);
        ActionId find(std::string_view name) const;
        void bind(ActionId id, Binding b);
        void clear_bindings(ActionId id);
        void set_dead_zone(ActionId id, float length);
        void inject(ActionId id, math::vec2 value);

        void update(const Input& in);
        void begin_tick() { ticking = true; }
        void end_tick();

        bool down(ActionId id) const { return actions[id].down; }

        bool pressed(ActionId id) const { return ticking ? actions[id].latched : actions[id].fresh; }

        float axis(ActionId id) const { return actions[id].value.x; }

        math::vec2 axis2(ActionId id) const { return actions[id].value; }

        u16 count() const { return u16(actions.size()); }

    private:
        struct Entry
        {
            std::string name;
            ActionKind kind;
            std::vector<Binding> bindings;
            math::vec2 value{};
            math::vec2 injected{};
            float deadZone = 0.0f;
            bool down = false, fresh = false, latched = false;
        };

        std::vector<Entry> actions;
        bool ticking = false;
    };
}
