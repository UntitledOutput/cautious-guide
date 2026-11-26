#include "game/ui/match_intro.hpp"

#include "core/engine.hpp"
#include "game/ui/ui_context.hpp"
#include "scene/transform.hpp"

#include <utility>
#include <algorithm>

namespace ui
{
    namespace
    {
        constexpr const char* standby_layout = "Cmn_StandbyScene_00";
        constexpr const char* name_layout = "VS_MiiName_00";
        constexpr float tag_height = 26.0f;
        constexpr float tag_leave_seconds = 0.6f;
    }

    MatchIntro::MatchIntro(UiContext& ui, std::string_view stageLabel, std::string_view modeLabel,
                           std::string_view ruleLabel)
    {
        standby = ui.make(standby_layout);
        if (!standby)
            return;
        const std::u16string stage = ui.common("VSStageName", stageLabel);
        const auto one_line = [](std::u16string text)
        {
            for (char16_t& c : text)
                if (c == u'\n' || c == u'\r')
                    c = u' ';
            return text;
        };
        const std::u16string mode = one_line(ui.common("VSGameModeName", modeLabel));
        const std::u16string rule = one_line(ui.common("VSRuleName", ruleLabel));
        for (const char* p : {"T_PlaceName_00", "T_PlaceName_01"})
            standby->set_text(p, stage);
        for (const char* p : {"T_Game_00", "T_Game_01"})
            standby->set_text(p, mode);
        for (const char* p : {"T_Rule_00", "T_Rule_01"})
            standby->set_text(p, rule);
    }

    void MatchIntro::show_standby()
    {
        if (!standby || standbyShown)
            return;
        standbyShown = true;
        standbyLeaving = false;
        standby->play("In");
    }

    void MatchIntro::hide_standby()
    {
        if (!standby || !standbyShown || standbyLeaving)
            return;
        standbyLeaving = true;
        if (!standby->play("Out"))
            standbyShown = false;
    }

    void MatchIntro::set_name_tags(UiContext& ui, const std::vector<NameTagTarget>& targets, int localTeam)
    {
        tags.clear();
        for (const NameTagTarget& t : targets)
        {
            Tag tag;
            tag.target = t;
            tag.layout = ui.make(name_layout);
            if (!tag.layout)
                continue;
            for (const char* p : {"T_MiiName_00", "T_MiiName_01"})
                tag.layout->set_text(p, t.name);
            TeamPalette palette = team_palette();
            if (palette.valid && t.team != localTeam)
                std::swap(palette.mine, palette.rival);
            tag.layout->set_palette(palette);
            if (const PaneState* name = tag.layout->pane("N_Name_00"))
                tag.anchor = {name->translate.x, name->translate.y};
            tags.push_back(std::move(tag));
        }
    }

    void MatchIntro::show_name_tags()
    {
        tagsShown = true;
        tagsLeaving = false;
    }

    void MatchIntro::hide_name_tags()
    {
        if (!tagsShown || tagsLeaving)
            return;
        tagsLeaving = true;
        tagsLeaveTime = 0.0f;
        for (Tag& t : tags)
            if (t.entered && t.layout)
                t.layout->play("Out");
    }

    void MatchIntro::update(Engine& engine, float seconds)
    {
        if (standby && standbyShown)
        {
            standby->update(seconds);
            if (standbyLeaving && !standby->is_playing("Out"))
            {
                standbyShown = false;
                standbyLeaving = false;
            }
        }

        if (!tagsShown)
            return;
        if (tagsLeaving)
        {
            tagsLeaveTime += seconds;
            if (tagsLeaveTime >= tag_leave_seconds)
            {
                tagsShown = false;
                tagsLeaving = false;
                for (Tag& t : tags)
                    t.entered = false;
            }
        }

        auto& w = engine.world();
        const graphics::CameraData& cam = engine.renderer().camera();
        const math::vec2 canvas = engine.renderer().ui_canvas();
        for (Tag& t : tags)
        {
            if (!t.layout)
                continue;
            const scene::Transform* tr = w.try_get<scene::Transform>(t.target.entity);
            t.onScreen = false;
            if (tr)
            {
                const math::vec3 head = tr->position + math::vec3{0, tag_height, 0};
                const math::vec4 clip = cam.viewProjection * math::vec4{head.x, head.y, head.z, 1.0f};
                if (clip.w > 0.1f)
                {
                    const float x = clip.x / clip.w, y = clip.y / clip.w;
                    if (std::abs(x) < 1.1f && std::abs(y) < 1.1f)
                    {
                        t.onScreen = true;
                        t.layout->position = {x * canvas.x * 0.5f - t.anchor.x, y * canvas.y * 0.5f - t.anchor.y};
                    }
                }
            }
            if (t.onScreen && !t.entered && !tagsLeaving)
            {
                t.entered = true;
                t.layout->play("In");
                t.layout->play("Loop");
            }
            t.layout->update(seconds);
        }
    }

    void MatchIntro::draw(graphics::RenderMgr& r) const
    {
        if (tagsShown)
            for (const Tag& t : tags)
                if (t.layout && t.entered && t.onScreen)
                    t.layout->draw(r);
        if (standby && standbyShown)
            standby->draw(r);
    }
}
