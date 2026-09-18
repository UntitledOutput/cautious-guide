#include "debug/editor_ui.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace debug
{
    namespace
    {
        constexpr float ui_margin = 10.0f;

        float snap_frame(float t) { return std::round(t * editor_fps) / editor_fps; }

        struct DragState
        {
            ImGuiID id = 0;
            float origin = 0.0f;
        };

        DragState drag;

        u32 fade(u32 color, float alpha)
        {
            const u32 a = u32(float((color >> IM_COL32_A_SHIFT) & 0xFF) * alpha);
            return (color & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
        }

        float tick_step(float pixelsPerSecond)
        {
            constexpr int frames[] = {1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 1200, 3600};
            for (int f : frames)
                if (float(f) / editor_fps * pixelsPerSecond >= 46.0f)
                    return float(f) / editor_fps;
            return 3600.0f / editor_fps;
        }

        void draggable(TrackEdit& out, int lane, int clip, int marker, float origin, float pixelsPerSecond,
                       float length)
        {
            if (ImGui::IsItemActivated())
            {
                drag.id = ImGui::GetItemID();
                drag.origin = origin;
                out.lane = lane;
                out.clip = clip;
                out.marker = marker;
                out.clicked = true;
                out.value = origin;
            }
            if (ImGui::IsItemActive() && drag.id == ImGui::GetItemID() &&
                ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f))
            {
                const float delta = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).x / pixelsPerSecond;
                out.lane = lane;
                out.clip = clip;
                out.marker = marker;
                out.moved = true;
                out.value = std::clamp(snap_frame(drag.origin + delta), 0.0f, length);
            }
            if (ImGui::IsItemDeactivated() && drag.id == ImGui::GetItemID())
            {
                out.lane = lane;
                out.clip = clip;
                out.marker = marker;
                out.released = true;
                drag.id = 0;
            }
        }
    }

    float button_width(const char* label)
    {
        return ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f;
    }

    float toggle_width(const char* label)
    {
        return ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x +
               ImGui::CalcTextSize(label, nullptr, true).x;
    }

    void same_line_if_fits(float width)
    {
        ImGui::SameLine();
        if (ImGui::GetContentRegionAvail().x < width)
            ImGui::NewLine();
    }

    bool combo_list(const char* label, std::string& value, const std::vector<std::string>& items, const char* search)
    {
        bool changed = false;
        if (ImGui::BeginCombo(label, value.c_str(), ImGuiComboFlags_HeightLarge))
        {
            for (const std::string& item : items)
            {
                if (search && search[0] && item.find(search) == std::string::npos)
                    continue;
                const bool chosen = item == value;
                if (ImGui::Selectable(item.c_str(), chosen))
                {
                    value = item;
                    changed = true;
                }
                if (chosen)
                    ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        return changed;
    }

    bool input_string(const char* label, std::string& value, const char* hint)
    {
        char buf[512];
        const size_t n = std::min(value.size(), sizeof(buf) - 1);
        std::memcpy(buf, value.data(), n);
        buf[n] = 0;
        const bool changed = hint ? ImGui::InputTextWithHint(label, hint, buf, sizeof(buf))
                                  : ImGui::InputText(label, buf, sizeof(buf));
        if (changed)
            value = buf;
        return changed;
    }

    bool advance_timeline(TimelineState& s, float dt)
    {
        if (!s.playing)
            return false;
        s.time += dt * s.speed;
        if (s.length > 0.0f)
        {
            if (s.loop)
                s.time = std::fmod(s.time, s.length);
            else if (s.time >= s.length)
            {
                s.time = s.length;
                s.playing = false;
            }
        }
        return true;
    }

    TimelineResult timeline_controls(TimelineState& s, u32 flags)
    {
        TimelineResult r;
        if (ImGui::Button(s.playing ? "Pause" : "Play"))
        {
            s.playing = !s.playing;
            r.toggled = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("|<"))
        {
            s.time = 0.0f;
            r.restarted = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("<"))
        {
            s.time = std::max(0.0f, s.time - 1.0f / editor_fps);
            r.stepped = true;
        }
        ImGui::SameLine();
        if (ImGui::Button(">"))
        {
            s.time = std::min(s.length, s.time + 1.0f / editor_fps);
            r.stepped = true;
        }
        if (!(flags & TimelineNoLoop))
        {
            same_line_if_fits(toggle_width("Loop"));
            ImGui::Checkbox("Loop", &s.loop);
        }
        const float field = 90.0f;
        const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
        if (!(flags & TimelineNoSpeed))
        {
            same_line_if_fits(field + spacing + ImGui::CalcTextSize("Speed").x);
            ImGui::SetNextItemWidth(field);
            ImGui::SliderFloat("Speed", &s.speed, 0.05f, 2.0f, "%.2fx");
        }
        if (!(flags & TimelineNoLength))
        {
            same_line_if_fits(field + spacing + ImGui::CalcTextSize("Length").x);
            ImGui::SetNextItemWidth(field);
            float lengthFrames = s.length * editor_fps;
            if (ImGui::DragFloat("Length", &lengthFrames, 1.0f, 1.0f, 36000.0f, "%.0f f"))
                s.length = std::max(lengthFrames, 1.0f) / editor_fps;
        }
        if (flags & TimelineFit)
        {
            same_line_if_fits(button_width("Fit"));
            if (ImGui::Button("Fit"))
                r.fit = true;
        }
        same_line_if_fits(ImGui::CalcTextSize("0000.0 / 0000 f").x);
        ImGui::TextDisabled("%.1f / %.0f f", s.time * editor_fps, s.length * editor_fps);

        float frame = s.time * editor_fps;
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::SliderFloat("##scrub", &frame, 0.0f, s.length * editor_fps, "frame %.1f"))
        {
            s.time = frame / editor_fps;
            r.scrubbed = true;
        }
        return r;
    }

    float timeline_window(const char* title, TimelineState& s, u32 flags, TimelineResult* result,
                          const std::function<void()>& below)
    {
        const ImGuiViewport* view = ImGui::GetMainViewport();
        const float width = std::max(view->Size.x - ui_margin * 2.0f, 200.0f);
        ImGui::SetNextWindowPos(ImVec2(view->Pos.x + ui_margin, view->Pos.y + view->Size.y - ui_margin),
                                ImGuiCond_Always, ImVec2(0.0f, 1.0f));
        ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f), ImVec2(width, view->Size.y * 0.55f));
        constexpr ImGuiWindowFlags windowFlags = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                                                 ImGuiWindowFlags_NoSavedSettings |
                                                 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse;
        float height = 0.0f;
        if (ImGui::Begin(title, nullptr, windowFlags))
        {
            const TimelineResult r = timeline_controls(s, flags);
            if (result)
                *result = r;
            if (below)
                below();
            height = ImGui::GetWindowHeight();
        }
        ImGui::End();
        return height;
    }

    TrackEdit track_view(const char* id, TimelineState& s, std::span<const TrackLane> lanes, float laneHeight,
                         float headerWidth)
    {
        TrackEdit out;
        ImGui::PushID(id);

        constexpr float rulerHeight = 18.0f;
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float width = std::max(ImGui::GetContentRegionAvail().x, headerWidth + 80.0f);
        const float trackX = origin.x + headerWidth;
        const float trackW = width - headerWidth - 6.0f;
        const float length = std::max(s.length, 1.0f / editor_fps);
        const float pps = trackW / length;
        const float totalH = rulerHeight + float(lanes.size()) * laneHeight;
        const auto to_x = [&](float t) { return trackX + t * pps; };
        const auto to_t = [&](float x) { return std::clamp((x - trackX) / pps, 0.0f, length); };

        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(origin, ImVec2(origin.x + width, origin.y + totalH), IM_COL32(24, 24, 28, 255));
        dl->AddRectFilled(ImVec2(trackX, origin.y), ImVec2(trackX + trackW, origin.y + rulerHeight),
                          IM_COL32(40, 40, 46, 255));

        const float step = tick_step(pps);
        char tick[32];
        for (float t = 0.0f; t <= length + 1e-4f; t += step)
        {
            const float x = to_x(t);
            dl->AddLine(ImVec2(x, origin.y + rulerHeight - 6.0f), ImVec2(x, origin.y + totalH),
                        IM_COL32(255, 255, 255, 22));
            std::snprintf(tick, sizeof(tick), "%.0f", t * editor_fps);
            dl->AddText(ImVec2(x + 2.0f, origin.y + 1.0f), IM_COL32(200, 200, 200, 180), tick);
        }

        for (size_t i = 0; i < lanes.size(); ++i)
        {
            const TrackLane& lane = lanes[i];
            const float y = origin.y + rulerHeight + float(i) * laneHeight;
            ImGui::PushID(int(i));

            const u32 headerBg = lane.selected ? IM_COL32(70, 90, 130, 255) : IM_COL32(36, 36, 42, 255);
            dl->AddRectFilled(ImVec2(origin.x, y), ImVec2(trackX - 2.0f, y + laneHeight - 1.0f), headerBg);
            dl->PushClipRect(ImVec2(origin.x, y), ImVec2(trackX - 4.0f, y + laneHeight), true);
            dl->AddText(ImVec2(origin.x + 6.0f, y + (laneHeight - ImGui::GetFontSize()) * 0.5f),
                        IM_COL32(230, 230, 230, 255), lane.name.c_str());
            dl->PopClipRect();
            dl->AddLine(ImVec2(trackX, y + laneHeight - 1.0f), ImVec2(trackX + trackW, y + laneHeight - 1.0f),
                        IM_COL32(255, 255, 255, 14));

            for (size_t m = 0; m < lane.markers.size(); ++m)
            {
                const TrackMarker& marker = lane.markers[m];
                const float x = to_x(marker.time);
                const float cy = y + laneHeight * 0.5f;
                const float r = laneHeight * 0.32f;
                ImGui::SetCursorScreenPos(ImVec2(x - r, y + 1.0f));
                ImGui::PushID(int(1000 + m));
                ImGui::InvisibleButton("##marker", ImVec2(r * 2.0f, laneHeight - 2.0f));
                draggable(out, int(i), -1, int(m), marker.time, pps, length);
                const bool hot = ImGui::IsItemHovered() || marker.selected;
                if (ImGui::IsItemHovered() && !marker.label.empty())
                    ImGui::SetTooltip("%s  (%.0f f)", marker.label.c_str(), marker.time * editor_fps);
                ImGui::PopID();
                const u32 col = marker.color ? marker.color : IM_COL32(240, 200, 80, 255);
                dl->AddQuadFilled(ImVec2(x, cy - r), ImVec2(x + r, cy), ImVec2(x, cy + r), ImVec2(x - r, cy),
                                  hot ? col : fade(col, 0.75f));
                if (marker.selected)
                    dl->AddQuad(ImVec2(x, cy - r - 1.0f), ImVec2(x + r + 1.0f, cy), ImVec2(x, cy + r + 1.0f),
                                ImVec2(x - r - 1.0f, cy), IM_COL32(255, 255, 255, 255), 1.5f);
                if (!marker.label.empty() && pps * 0.25f > ImGui::CalcTextSize(marker.label.c_str()).x)
                    dl->AddText(ImVec2(x + r + 2.0f, y + (laneHeight - ImGui::GetFontSize()) * 0.5f),
                                IM_COL32(220, 220, 220, 200), marker.label.c_str());
            }

            for (size_t c = 0; c < lane.clips.size(); ++c)
            {
                const TrackClip& clip = lane.clips[c];
                const float x0 = to_x(clip.start);
                const float x1 = std::max(to_x(clip.start + clip.length), x0 + 8.0f);
                ImGui::SetCursorScreenPos(ImVec2(x0, y + 2.0f));
                ImGui::PushID(int(c));
                ImGui::InvisibleButton("##clip", ImVec2(x1 - x0, laneHeight - 4.0f));
                draggable(out, int(i), int(c), -1, clip.start, pps, length);
                const bool hot = ImGui::IsItemHovered();
                if (hot)
                    ImGui::SetTooltip("%s\nstart %.0f f  length %.0f f", clip.label.c_str(), clip.start * editor_fps,
                                      clip.length * editor_fps);
                ImGui::PopID();
                const u32 col = clip.color ? clip.color : track_color(int(i));
                dl->AddRectFilled(ImVec2(x0, y + 2.0f), ImVec2(x1, y + laneHeight - 3.0f),
                                  hot || clip.selected ? col : fade(col, 0.7f), 3.0f);
                if (clip.selected)
                    dl->AddRect(ImVec2(x0, y + 2.0f), ImVec2(x1, y + laneHeight - 3.0f), IM_COL32(255, 255, 255, 255),
                                3.0f, 0, 1.5f);
                dl->PushClipRect(ImVec2(x0 + 2.0f, y), ImVec2(x1 - 2.0f, y + laneHeight), true);
                dl->AddText(ImVec2(x0 + 4.0f, y + (laneHeight - ImGui::GetFontSize()) * 0.5f),
                            IM_COL32(15, 15, 15, 255), clip.label.c_str());
                dl->PopClipRect();
            }

            ImGui::SetCursorScreenPos(ImVec2(origin.x, y));
            ImGui::InvisibleButton("##header", ImVec2(headerWidth - 2.0f, laneHeight - 1.0f));
            if (ImGui::IsItemClicked())
            {
                out.lane = int(i);
                out.laneClicked = true;
                out.laneTime = s.time;
            }
            ImGui::SetCursorScreenPos(ImVec2(trackX, y));
            ImGui::InvisibleButton("##lane", ImVec2(trackW, laneHeight - 1.0f));
            if (ImGui::IsItemClicked())
            {
                out.lane = int(i);
                out.laneClicked = true;
                out.laneTime = snap_frame(to_t(ImGui::GetIO().MousePos.x));
            }
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            {
                out.lane = int(i);
                out.laneDoubleClicked = true;
                out.laneTime = snap_frame(to_t(ImGui::GetIO().MousePos.x));
            }
            ImGui::PopID();
        }

        ImGui::SetCursorScreenPos(ImVec2(trackX, origin.y));
        ImGui::InvisibleButton("##ruler", ImVec2(trackW, rulerHeight));
        if (ImGui::IsItemActive())
        {
            s.time = snap_frame(to_t(ImGui::GetIO().MousePos.x));
            out.scrubbed = true;
        }

        const float px = to_x(std::clamp(s.time, 0.0f, length));
        dl->AddLine(ImVec2(px, origin.y), ImVec2(px, origin.y + totalH), IM_COL32(255, 80, 80, 255), 2.0f);
        dl->AddTriangleFilled(ImVec2(px - 5.0f, origin.y), ImVec2(px + 5.0f, origin.y), ImVec2(px, origin.y + 7.0f),
                              IM_COL32(255, 80, 80, 255));

        ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + totalH));
        ImGui::Dummy(ImVec2(width, 2.0f));
        ImGui::PopID();
        return out;
    }

    u32 track_color(int index)
    {
        constexpr u32 palette[] = {IM_COL32(110, 190, 250, 255), IM_COL32(250, 170, 90, 255),
                                   IM_COL32(140, 220, 120, 255), IM_COL32(230, 120, 200, 255),
                                   IM_COL32(240, 220, 110, 255), IM_COL32(150, 150, 250, 255),
                                   IM_COL32(110, 220, 210, 255), IM_COL32(240, 130, 120, 255)};
        return palette[size_t(std::abs(index)) % (sizeof(palette) / sizeof(palette[0]))];
    }
}
