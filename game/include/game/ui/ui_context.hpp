#pragma once
#include "game/ui/layout.hpp"

#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>

class Engine;

namespace ui
{
    std::u16string to_u16(std::string_view text);
    std::u16string format_numbers(std::u16string_view message, std::initializer_list<long long> values);

    class UiContext
    {
    public:
        explicit UiContext(Engine& engine);

        std::unique_ptr<LayoutInstance> make(std::string_view layout);
        std::u16string common(std::string_view file, std::string_view label) const;
        std::u16string layout_text(std::string_view layout, std::string_view label) const;

        LayoutLibrary layouts;
        MessageLibrary layoutMessages;
        MessageLibrary commonMessages;
    };
}
