#include "game/ui/ui_context.hpp"

#include "core/engine.hpp"

#include <algorithm>
#include <string>

namespace ui
{
    std::u16string to_u16(std::string_view text)
    {
        std::u16string out;
        out.reserve(text.size());
        for (unsigned char c : text)
            out.push_back(char16_t(c));
        return out;
    }

    std::u16string format_numbers(std::u16string_view message, std::initializer_list<long long> values)
    {
        std::u16string out;
        out.reserve(message.size());
        for (size_t i = 0; i < message.size(); ++i)
        {
            const char16_t c = message[i];
            if (c != 0x0E || i + 3 >= message.size())
            {
                out.push_back(c);
                continue;
            }
            const u16 group = message[i + 1];
            const size_t params = message[i + 3] / 2;
            const size_t end = std::min(message.size(), i + 4 + params);
            if (group != 2)
            {
                out.append(message.substr(i, end - i));
                i = end - 1;
                continue;
            }
            const size_t slot = params > 3 && i + 7 < end ? size_t(message[i + 7] & 0xFF) : 0;
            if (slot < values.size())
                for (char ch : std::to_string(*(values.begin() + slot)))
                    out.push_back(char16_t(ch));
            i = end - 1;
        }
        return out;
    }

    UiContext::UiContext(Engine& engine)
        : layouts(engine)
        , layoutMessages(engine)
        , commonMessages(engine, "G:/Message/CommonMsg_USen.szs")
    {
    }

    std::unique_ptr<LayoutInstance> UiContext::make(std::string_view layout)
    {
        const LayoutResource* res = layouts.get(layout);
        if (!res)
            return nullptr;
        auto out = std::make_unique<LayoutInstance>(*res);
        out->apply_messages(layoutMessages);
        return out;
    }

    std::u16string UiContext::common(std::string_view file, std::string_view label) const
    {
        if (const msbt::File* f = commonMessages.find(file))
            if (const std::u16string* m = f->find(label))
                return *m;
        return to_u16(label);
    }

    std::u16string UiContext::layout_text(std::string_view layout, std::string_view label) const
    {
        if (const msbt::File* f = layoutMessages.find(layout))
            if (const std::u16string* m = f->find(label))
                return *m;
        return {};
    }
}
