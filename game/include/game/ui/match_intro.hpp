#pragma once
#include "ecs/entity.hpp"
#include "game/ui/layout.hpp"
#include "math/vector.hpp"

#include <memory>
#include <string>
#include <vector>

class Engine;

namespace graphics
{
    class RenderMgr;
}

namespace ui
{
    class UiContext;

    struct NameTagTarget
    {
        ecs::Entity entity = ecs::null_entity;
        std::u16string name;
        math::vec4 color{1, 1, 1, 1};
    };

    class MatchIntro
    {
    public:
        MatchIntro(UiContext& ui, std::string_view stageLabel, std::string_view modeLabel,
                   std::string_view ruleLabel);

        void show_standby();
        void hide_standby();
        bool standby_visible() const { return standbyShown; }

        void set_name_tags(UiContext& ui, const std::vector<NameTagTarget>& targets);
        void show_name_tags();
        void hide_name_tags();

        void update(Engine& engine, float seconds);
        void draw(graphics::RenderMgr& r) const;

    private:
        struct Tag
        {
            NameTagTarget target;
            std::unique_ptr<LayoutInstance> layout;
            math::vec2 anchor{0, 0};
            bool onScreen = false;
            bool entered = false;
        };

        std::unique_ptr<LayoutInstance> standby;
        bool standbyShown = false;
        bool standbyLeaving = false;
        std::vector<Tag> tags;
        bool tagsShown = false;
        bool tagsLeaving = false;
        float tagsLeaveTime = 0.0f;
    };
}
