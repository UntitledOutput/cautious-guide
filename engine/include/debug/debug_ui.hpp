#pragma once
#include "math/matrix.hpp"

enum PrimitiveType : int;
class Engine;

namespace debug
{
    void show_popup(std::string msg);
    void updateDebugMenu(Engine& engine, float delta);

    void draw(Engine& engine, PrimitiveType type, math::mat4 matrix);

    void draw_shader_errors(Engine& engine);
}
