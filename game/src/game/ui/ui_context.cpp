#include "game/ui/ui_context.hpp"

#include "core/engine.hpp"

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
}
