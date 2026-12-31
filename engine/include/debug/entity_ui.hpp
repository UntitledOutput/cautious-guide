#pragma once
#include "core/types.hpp"
#include "ecs/world.hpp"

#include <functional>
#include <string>
#include <utility>
#include <vector>

class Engine;

namespace debug
{
    using ComponentFinder = std::function<void*(ecs::World&, ecs::Entity)>;
    using ComponentDrawer = std::function<void(Engine&, void*)>;

    void add_component_ui(std::string title, ComponentFinder find, ComponentDrawer draw);

    template <typename T>
    void add_component_ui(std::string title, std::function<void(Engine&, T&)> draw)
    {
        add_component_ui(
            std::move(title), [](ecs::World& w, ecs::Entity e) -> void* { return w.try_get<T>(e); },
            [draw = std::move(draw)](Engine& engine, void* component) { draw(engine, *static_cast<T*>(component)); });
    }

    // one name for each bit and an empty one shows its number
    void set_layer_names(std::vector<std::string> names);
    bool layer_field(const char* label, u32& layers);

    std::string entity_name(Engine& engine, ecs::Entity e);
    void select_entity(ecs::Entity e);
    void entity_field(Engine& engine, const char* label, ecs::Entity e);

    void draw_components(Engine& engine, ecs::Entity e);
}
