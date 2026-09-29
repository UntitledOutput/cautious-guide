#pragma once

#include <string>
#include <string_view>

struct ImDrawData;

namespace debug
{
    void prepare_ui_style();
    bool set_ui_style(std::string_view name);
    std::string ui_style();
    void set_ui_scale(float value);
    float ui_scale();
    float ui_px(float pixels);
    float panel_width(float share, float low, float high);
    void draw_ui_style_picker();
    void linearize_ui(ImDrawData& data);
}
