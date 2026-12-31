#pragma once
#include "math/matrix.hpp"

#include <functional>
#include <string>
#include <vector>

enum PrimitiveType : int;
class Engine;

namespace debug
{
    void show_popup(std::string msg);
    void set_debug_views(std::vector<std::string> names, std::function<void(Engine&, int)> apply);
    void show_entities(bool show);
    void add_menu_button(std::string label, std::function<void()> action);
    void updateDebugMenu(Engine& engine, float delta, bool enabled);

    void draw(Engine& engine, PrimitiveType type, math::mat4 matrix);

    void draw_shader_errors(Engine& engine);
}
