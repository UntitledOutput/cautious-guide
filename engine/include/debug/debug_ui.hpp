#pragma once
#include "math/matrix.hpp"

#include <functional>
#include <string>

enum PrimitiveType : int;
class Engine;

namespace debug
{
    void show_popup(std::string msg);
    void add_menu_button(std::string label, std::function<void()> action);
    void updateDebugMenu(Engine& engine, float delta, bool enabled);

    void draw(Engine& engine, PrimitiveType type, math::mat4 matrix);

    void draw_shader_errors(Engine& engine);
}
