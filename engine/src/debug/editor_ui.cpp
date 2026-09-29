#include "debug/editor_ui.hpp"
#include "debug/ui_style.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <utility>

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
            float mouse = 0.0f;
            bool moved = false;
        };

        struct BoxState
        {
            ImGuiID id = 0;
            ImVec2 from{0, 0};
            bool active = false;
        };

        struct RegionState
        {
            int mode = 0;
            float anchor = 0.0f;
            float start = 0.0f;
            float end = 0.0f;
        };

        struct LaneDrag
        {
            ImGuiID id = 0;
            int lane = -1;
            bool moved = false;
        };

        struct HitRect
        {
            TrackPick pick;
            float x0, y0, x1, y1;
        };

        DragState drag;
        BoxState box;
        RegionState region;
        LaneDrag laneDrag;
        std::unordered_map<ImGuiID, std::vector<std::vector<int>>> laneRows;

        constexpr float drag_threshold = 3.0f;
        constexpr float span_bar = 4.0f;
        constexpr float edge_grab = 5.0f;

        bool additive_click()
        {
            const ImGuiIO& io = ImGui::GetIO();
            return io.KeyCtrl || io.KeySuper || io.KeyShift;
        }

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

        std::vector<int> pack_rows(const TrackLane& lane, int& count)
        {
            std::vector<int> rows(lane.clips.size(), 0);
            std::vector<std::vector<std::pair<float, float>>> used;
            for (size_t c = 0; c < lane.clips.size(); ++c)
            {
                const TrackClip& clip = lane.clips[c];
                if (clip.span || clip.passive)
                    continue;
                const float from = clip.start, to = clip.start + clip.length;
                size_t row = 0;
                for (; row < used.size(); ++row)
                    if (std::none_of(used[row].begin(), used[row].end(), [&](const auto& r)
                                     { return from < r.second - 1e-4f && to > r.first + 1e-4f; }))
                        break;
                if (row == used.size())
                    used.emplace_back();
                used[row].emplace_back(from, to);
                rows[c] = int(row);
            }
            count = std::max(1, int(used.size()));
            return rows;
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
            for (size_t i = 0; i < items.size(); ++i)
            {
                const std::string& item = items[i];
                if (search && search[0] && item.find(search) == std::string::npos)
                    continue;
                const bool chosen = item == value;
                ImGui::PushID(int(i));
                const bool picked = ImGui::Selectable(item.empty() ? "(none)" : item.c_str(), chosen);
                ImGui::PopID();
                if (picked)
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
            if (s.loop && s.has_region())
            {
                if (s.time >= s.loopEnd)
                    s.time = s.loopStart + std::fmod(s.time - s.loopStart, s.loopEnd - s.loopStart);
            }
            else if (s.loop)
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
                          const std::function<void()>& below, float maxShare)
    {
        const ImGuiViewport* view = ImGui::GetMainViewport();
        const float width = std::max(view->Size.x - ui_margin * 2.0f, 200.0f);
        ImGui::SetNextWindowPos(ImVec2(view->Pos.x + ui_margin, view->Pos.y + view->Size.y - ui_margin),
                                ImGuiCond_Always, ImVec2(0.0f, 1.0f));
        ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f), ImVec2(width, view->Size.y * maxShare));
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
                         float headerWidth, const TrackOptions& options)
    {
        TrackEdit out;
        ImGui::PushID(id);

        const ImGuiID viewId = ImGui::GetID("##view");
        const ImGuiIO& io = ImGui::GetIO();
        laneHeight = ui_px(laneHeight);
        headerWidth = ui_px(headerWidth);
        const float regionHeight = options.loopRegion ? ui_px(10.0f) : 0.0f;
        const float rulerHeight = ui_px(18.0f) + regionHeight;
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float width = std::max(ImGui::GetContentRegionAvail().x, headerWidth + 80.0f);
        const float trackX = origin.x + headerWidth;
        const float trackW = width - headerWidth - 6.0f;
        const float length = std::max(s.length, 1.0f / editor_fps);
        const float pps = trackW / length;
        const auto to_x = [&](float t) { return trackX + t * pps; };
        const auto to_t = [&](float x) { return std::clamp((x - trackX) / pps, 0.0f, length); };

        std::vector<std::vector<int>>& rows = laneRows[viewId];
        if (drag.id == 0 || rows.size() != lanes.size())
            rows.assign(lanes.size(), {});
        std::vector<float> laneY(lanes.size() + 1);
        std::vector<int> rowCount(lanes.size(), 1);
        laneY[0] = origin.y + rulerHeight;
        for (size_t i = 0; i < lanes.size(); ++i)
        {
            if (lanes[i].foldable && !lanes[i].folded)
            {
                if (rows[i].size() != lanes[i].clips.size())
                    rows[i] = pack_rows(lanes[i], rowCount[i]);
                for (int r : rows[i])
                    rowCount[i] = std::max(rowCount[i], r + 1);
            }
            else
                rows[i].assign(lanes[i].clips.size(), 0);
            laneY[i + 1] = laneY[i] + float(rowCount[i]) * laneHeight;
        }
        const float bottom = laneY.back();
        const float totalH = bottom - origin.y;

        std::vector<float> targets;
        const auto collect_targets = [&](const TrackPick& dragged, bool group)
        {
            targets = {0.0f, length, s.time};
            if (s.has_region())
            {
                targets.push_back(s.loopStart);
                targets.push_back(s.loopEnd);
            }
            for (size_t i = 0; i < lanes.size(); ++i)
            {
                for (size_t c = 0; c < lanes[i].clips.size(); ++c)
                {
                    const TrackClip& clip = lanes[i].clips[c];
                    if (clip.passive || clip.follows || TrackPick{int(i), int(c), -1} == dragged ||
                        (group && clip.selected))
                        continue;
                    targets.push_back(clip.start);
                    if (!clip.openEnd)
                        targets.push_back(clip.start + clip.length);
                }
                for (size_t m = 0; m < lanes[i].markers.size(); ++m)
                    if (!lanes[i].markers[m].follows && !(TrackPick{int(i), -1, int(m)} == dragged) &&
                        !(group && lanes[i].markers[m].selected))
                        targets.push_back(lanes[i].markers[m].time);
            }
        };
        float guide = -1.0f;
        const auto snap_shift = [&](std::initializer_list<float> edges)
        {
            float best = options.snapPixels / pps;
            float shift = 0.0f;
            guide = -1.0f;
            for (float edge : edges)
                for (float t : targets)
                    if (std::abs(t - edge) < best)
                    {
                        best = std::abs(t - edge);
                        shift = t - edge;
                        guide = t;
                    }
            return shift;
        };
        const bool snapping = options.snap && !io.KeyAlt;

        const auto draggable = [&](const TrackPick& pick, TrackPart part, float start, float span, bool selected,
                                   bool openEnd = false)
        {
            if (ImGui::IsItemActivated())
            {
                drag = {ImGui::GetItemID(), part == TrackPart::End ? start + span : start, io.MousePos.x, false};
                out.lane = pick.lane;
                out.clip = pick.clip;
                out.marker = pick.marker;
                out.part = part;
                out.clicked = true;
                out.additive = options.multi && additive_click();
                out.value = drag.origin;
            }
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            {
                out.lane = pick.lane;
                out.clip = pick.clip;
                out.marker = pick.marker;
                out.doubleClicked = true;
                out.value = start;
            }
            if (drag.id != ImGui::GetItemID())
                return;
            if (ImGui::IsItemActive())
            {
                drag.moved |= std::abs(io.MousePos.x - drag.mouse) >= drag_threshold;
                if (drag.moved)
                {
                    const bool group = options.multi && selected && part == TrackPart::Body;
                    float value = snap_frame(drag.origin + (io.MousePos.x - drag.mouse) / pps);
                    if (snapping)
                    {
                        collect_targets(pick, group);
                        const float raw = drag.origin + (io.MousePos.x - drag.mouse) / pps;
                        const float shift = part == TrackPart::Body && span > 0.0f && !openEnd ? snap_shift({raw, raw + span})
                                                                                   : snap_shift({raw});
                        if (guide >= 0.0f)
                            value = raw + shift;
                    }
                    const float current = part == TrackPart::End ? start + span : start;
                    float low = 0.0f;
                    if (part == TrackPart::End)
                        low = start + 1.0f / editor_fps;
                    else if (group)
                    {
                        float first = start;
                        for (const TrackLane& lane : lanes)
                        {
                            for (const TrackClip& c : lane.clips)
                                if (c.selected && !c.passive)
                                    first = std::min(first, c.start);
                            for (const TrackMarker& m : lane.markers)
                                if (m.selected)
                                    first = std::min(first, m.time);
                        }
                        low = start - first;
                    }
                    const float high = part == TrackPart::Start ? start + span - 1.0f / editor_fps : length;
                    out.lane = pick.lane;
                    out.clip = pick.clip;
                    out.marker = pick.marker;
                    out.part = part;
                    out.moved = true;
                    out.value = std::clamp(value, low, std::max(low, high));
                    out.step = out.value - current;
                }
            }
            if (ImGui::IsItemDeactivated())
            {
                out.lane = pick.lane;
                out.clip = pick.clip;
                out.marker = pick.marker;
                out.part = part;
                out.released = true;
                out.dragged = drag.moved;
                out.additive = options.multi && additive_click();
                drag = {};
            }
        };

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
            dl->AddText(ImVec2(x + 2.0f, origin.y + regionHeight + 1.0f), IM_COL32(200, 200, 200, 180), tick);
        }
        if (options.loopRegion)
        {
            dl->AddRectFilled(ImVec2(trackX, origin.y), ImVec2(trackX + trackW, origin.y + regionHeight),
                              IM_COL32(30, 30, 36, 255));
            if (s.has_region())
            {
                const float x0 = to_x(s.loopStart), x1 = to_x(std::min(s.loopEnd, length));
                dl->AddRectFilled(ImVec2(x0, origin.y), ImVec2(x1, origin.y + regionHeight),
                                  s.loop ? IM_COL32(110, 200, 140, 230) : IM_COL32(110, 200, 140, 110), 2.0f);
                dl->AddRectFilled(ImVec2(x0, origin.y + rulerHeight), ImVec2(x1, bottom), IM_COL32(110, 200, 140, 18));
            }
        }

        std::vector<HitRect> hits;
        int insertAt = -1;
        bool insertNested = false;
        for (size_t i = 0; i < lanes.size(); ++i)
        {
            const TrackLane& lane = lanes[i];
            const float y = laneY[i];
            const float h = laneY[i + 1] - y;
            const bool hasSpan = std::any_of(lane.clips.begin(), lane.clips.end(),
                                             [](const TrackClip& c) { return c.span; });
            const float indent = float(lane.depth) * ui_px(14.0f);
            ImGui::PushID(int(i));

            const u32 headerBg = lane.selected ? IM_COL32(70, 90, 130, 255)
                                 : lane.group  ? IM_COL32(52, 52, 62, 255)
                                               : IM_COL32(36, 36, 42, 255);
            dl->AddRectFilled(ImVec2(origin.x + indent, y), ImVec2(trackX - 2.0f, y + h - 1.0f), headerBg);
            if (lane.group)
                dl->AddRectFilled(ImVec2(trackX, y), ImVec2(trackX + trackW, y + h - 1.0f), IM_COL32(44, 44, 52, 255));
            const float textX = origin.x + indent + ui_px(lane.foldable ? 20.0f : 6.0f);
            const float textY = y + (laneHeight - ImGui::GetFontSize()) * 0.5f;
            dl->PushClipRect(ImVec2(origin.x, y), ImVec2(trackX - 4.0f, y + h), true);
            dl->AddText(ImVec2(textX, textY), IM_COL32(230, 230, 230, 255), lane.name.c_str());
            dl->PopClipRect();
            dl->AddLine(ImVec2(trackX, y + h - 1.0f), ImVec2(trackX + trackW, y + h - 1.0f),
                        IM_COL32(255, 255, 255, 14));

            for (const TrackClip& clip : lane.clips)
            {
                if (!clip.span)
                    continue;
                const float x0 = to_x(clip.start);
                const float x1 = std::min(std::max(to_x(clip.start + clip.length), x0 + 8.0f), std::max(trackX + trackW, x0 + 8.0f));
                dl->AddRectFilled(ImVec2(x0, y + 1.0f), ImVec2(x1, y + h - 2.0f),
                                  clip.color ? fade(clip.color, 0.5f) : IM_COL32(255, 255, 255, 20), 3.0f);
            }

            for (size_t m = 0; m < lane.markers.size(); ++m)
            {
                const TrackMarker& marker = lane.markers[m];
                const float x = to_x(marker.time);
                const float cy = y + laneHeight * 0.5f;
                const float r = laneHeight * 0.32f;
                ImGui::SetCursorScreenPos(ImVec2(x - r, y + 1.0f));
                ImGui::PushID(int(1000 + m));
                ImGui::InvisibleButton("##marker", ImVec2(r * 2.0f, laneHeight - 2.0f));
                const TrackPick pick{int(i), -1, int(m)};
                draggable(pick, TrackPart::Body, marker.time, 0.0f, marker.selected);
                hits.push_back({pick, x - r, y, x + r, y + laneHeight});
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
                const float labelWidth = ImGui::CalcTextSize(marker.label.c_str()).x;
                bool fits = pps * 0.25f > labelWidth;
                if (!fits && marker.labelIfFits)
                {
                    float room = trackX + trackW - x;
                    for (const TrackMarker& other : lane.markers)
                        if (other.time > marker.time)
                            room = std::min(room, to_x(other.time) - x - r);
                    fits = room > labelWidth + r + 4.0f;
                }
                if (!marker.label.empty() && fits)
                    dl->AddText(ImVec2(x + r + 2.0f, textY), IM_COL32(220, 220, 220, 200), marker.label.c_str());
            }

            for (size_t c = 0; c < lane.clips.size(); ++c)
            {
                const TrackClip& clip = lane.clips[c];
                if (clip.span)
                    continue;
                const float rowY = y + float(rows[i][c]) * laneHeight;
                const float x0 = to_x(clip.start);
                const float full = std::max(to_x(clip.start + clip.length), x0 + 8.0f);
                const float x1 = std::min(full, std::max(trackX + trackW, x0 + 8.0f));
                const float y0 = rowY + 2.0f;
                const float y1 = rowY + laneHeight - (hasSpan && rows[i][c] + 1 == rowCount[i] ? span_bar + 3.0f : 3.0f);
                const u32 col = clip.color ? clip.color : track_color(int(i));
                if (clip.passive)
                {
                    dl->AddRectFilled(ImVec2(x0, y0 + 4.0f), ImVec2(x1, y1 - 4.0f), fade(col, 0.45f), 2.0f);
                    continue;
                }
                const TrackPick pick{int(i), int(c), -1};
                ImGui::PushID(int(c));
                bool hot = false;
                if (clip.trim && full == x1 && x1 - x0 > edge_grab * 2.0f)
                {
                    ImGui::SetCursorScreenPos(ImVec2(x1 - edge_grab, y0));
                    ImGui::InvisibleButton("##trim", ImVec2(edge_grab + 2.0f, y1 - y0));
                    if (ImGui::IsItemHovered() || ImGui::IsItemActive())
                    {
                        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
                        hot = true;
                    }
                    draggable(pick, TrackPart::End, clip.start, clip.length, clip.selected);
                }
                ImGui::SetCursorScreenPos(ImVec2(x0, y0));
                ImGui::InvisibleButton("##clip", ImVec2(x1 - x0, y1 - y0));
                draggable(pick, TrackPart::Body, clip.start, clip.length, clip.selected, clip.openEnd);
                hits.push_back({pick, x0, y0, x1, y1});
                hot |= ImGui::IsItemHovered();
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("%s\nstart %.0f f  length %.0f f", clip.label.c_str(), clip.start * editor_fps,
                                      clip.length * editor_fps);
                ImGui::PopID();
                dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), hot || clip.selected ? col : fade(col, 0.7f), 3.0f);
                if (clip.selected)
                    dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(255, 255, 255, 255), 3.0f, 0, 1.5f);
                dl->PushClipRect(ImVec2(x0 + 2.0f, rowY), ImVec2(x1 - 2.0f, rowY + laneHeight), true);
                dl->AddText(ImVec2(x0 + 4.0f, (y0 + y1 - ImGui::GetFontSize()) * 0.5f), IM_COL32(15, 15, 15, 255),
                            clip.label.c_str());
                dl->PopClipRect();
            }

            for (size_t c = 0; c < lane.clips.size(); ++c)
            {
                const TrackClip& clip = lane.clips[c];
                if (!clip.span)
                    continue;
                const float x0 = to_x(clip.start);
                const float x1 = std::min(std::max(to_x(clip.start + clip.length), x0 + 8.0f), std::max(trackX + trackW, x0 + 8.0f));
                const float y0 = y + h - span_bar - 2.0f;
                const TrackPick pick{int(i), int(c), -1};
                bool hot = false;
                ImGui::PushID(int(c));
                const auto edge = [&](const char* name, float x, TrackPart part)
                {
                    ImGui::SetCursorScreenPos(ImVec2(x, y0));
                    ImGui::InvisibleButton(name, ImVec2(edge_grab + 2.0f, span_bar + 2.0f));
                    if (ImGui::IsItemHovered() || ImGui::IsItemActive())
                    {
                        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
                        hot = true;
                    }
                    draggable(pick, part, clip.start, clip.length, clip.selected);
                };
                edge("##spanstart", x0, TrackPart::Start);
                edge("##spanend", x1 - edge_grab - 2.0f, TrackPart::End);
                ImGui::SetCursorScreenPos(ImVec2(x0, y0));
                ImGui::InvisibleButton("##span", ImVec2(x1 - x0, span_bar + 2.0f));
                draggable(pick, TrackPart::Body, clip.start, clip.length, clip.selected);
                hot |= ImGui::IsItemHovered() || ImGui::IsItemActive();
                if (hot)
                    ImGui::SetTooltip("%s\n%.0f f to %.0f f", clip.label.c_str(), clip.start * editor_fps,
                                      (clip.start + clip.length) * editor_fps);
                ImGui::PopID();
                dl->AddRectFilled(ImVec2(x0, y0 + 1.0f), ImVec2(x1, y0 + 1.0f + span_bar),
                                  clip.selected ? IM_COL32(255, 255, 255, 255)
                                  : hot         ? IM_COL32(255, 255, 255, 190)
                                                : IM_COL32(255, 255, 255, 90),
                                  2.0f);
            }

            if (lane.foldable)
            {
                ImGui::SetCursorScreenPos(ImVec2(origin.x + indent, y));
                ImGui::InvisibleButton("##fold", ImVec2(ui_px(18.0f), laneHeight - 1.0f));
                if (ImGui::IsItemClicked())
                {
                    out.lane = int(i);
                    out.foldToggled = true;
                }
                const ImVec2 c(origin.x + indent + ui_px(9.0f), y + laneHeight * 0.5f);
                const u32 col = ImGui::IsItemHovered() ? IM_COL32(255, 255, 255, 255) : IM_COL32(190, 190, 190, 255);
                if (lane.folded)
                    dl->AddTriangleFilled(ImVec2(c.x - 3.0f, c.y - 4.5f), ImVec2(c.x + 4.0f, c.y),
                                          ImVec2(c.x - 3.0f, c.y + 4.5f), col);
                else
                    dl->AddTriangleFilled(ImVec2(c.x - 4.5f, c.y - 3.0f), ImVec2(c.x + 4.5f, c.y - 3.0f),
                                          ImVec2(c.x, c.y + 4.0f), col);
            }
            ImGui::SetCursorScreenPos(ImVec2(origin.x, y));
            ImGui::InvisibleButton("##header", ImVec2(headerWidth - 2.0f, h - 1.0f));
            if (ImGui::IsItemClicked())
            {
                out.lane = int(i);
                out.laneClicked = true;
                out.laneTime = s.time;
                out.additive = options.multi && additive_click();
            }
            if (options.reorder)
            {
                if (ImGui::IsItemActivated())
                    laneDrag = {ImGui::GetItemID(), int(i), false};
                if (laneDrag.id == ImGui::GetItemID())
                {
                    if (std::abs(ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, 0.0f).y) > 5.0f)
                        laneDrag.moved = true;
                    if (laneDrag.moved)
                    {
                        insertAt = 0;
                        while (insertAt < int(lanes.size()) &&
                               io.MousePos.y > (laneY[size_t(insertAt)] + laneY[size_t(insertAt) + 1]) * 0.5f)
                            ++insertAt;
                        if (!lane.group && insertAt > 0)
                        {
                            const TrackLane& above = lanes[size_t(insertAt - 1)];
                            const bool open = above.depth > 0 || (above.group && !above.folded);
                            const bool inside = insertAt < int(lanes.size()) && lanes[size_t(insertAt)].depth > 0;
                            insertNested = open && (inside || io.MousePos.x > origin.x + ui_px(34.0f));
                        }
                        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
                        const float top = ImGui::GetWindowPos().y, low = top + ImGui::GetWindowHeight();
                        if (io.MousePos.y < top + 12.0f)
                            ImGui::SetScrollY(std::max(0.0f, ImGui::GetScrollY() - 6.0f));
                        else if (io.MousePos.y > low - 12.0f)
                            ImGui::SetScrollY(std::min(ImGui::GetScrollMaxY(), ImGui::GetScrollY() + 6.0f));
                    }
                    if (ImGui::IsItemDeactivated())
                    {
                        if (laneDrag.moved)
                        {
                            out.reorderFrom = laneDrag.lane;
                            out.reorderTo = insertAt;
                            out.reorderNested = insertNested;
                        }
                        laneDrag = {};
                    }
                }
            }
            ImGui::SetCursorScreenPos(ImVec2(trackX, y));
            ImGui::InvisibleButton("##lane", ImVec2(trackW, h - 1.0f));
            if (ImGui::IsItemClicked())
            {
                out.lane = int(i);
                out.laneClicked = true;
                out.laneTime = snap_frame(to_t(io.MousePos.x));
                out.additive = options.multi && additive_click();
            }
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            {
                out.lane = int(i);
                out.laneDoubleClicked = true;
                out.laneTime = snap_frame(to_t(io.MousePos.x));
            }
            if (options.multi)
            {
                if (ImGui::IsItemActivated())
                    box = {ImGui::GetItemID(), io.MousePos, false};
                if (box.id == ImGui::GetItemID() && ImGui::IsItemActive() && !box.active &&
                    (std::abs(io.MousePos.x - box.from.x) > drag_threshold ||
                     std::abs(io.MousePos.y - box.from.y) > drag_threshold))
                {
                    box.active = true;
                    out.boxStarted = true;
                    out.additive = additive_click();
                }
                if (box.id == ImGui::GetItemID() && ImGui::IsItemDeactivated())
                    box = {};
            }
            ImGui::PopID();
        }

        if (options.multi && box.active)
        {
            const float x0 = std::min(box.from.x, io.MousePos.x), x1 = std::max(box.from.x, io.MousePos.x);
            const float y0 = std::min(box.from.y, io.MousePos.y), y1 = std::max(box.from.y, io.MousePos.y);
            out.boxing = true;
            for (const HitRect& h : hits)
                if (h.x0 <= x1 && h.x1 >= x0 && h.y0 <= y1 && h.y1 >= y0)
                    out.box.push_back(h.pick);
            dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(120, 170, 255, 40));
            dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(120, 170, 255, 220));
        }
        if (insertAt >= 0)
        {
            const float y = laneY[size_t(insertAt)];
            dl->AddLine(ImVec2(origin.x + (insertNested ? ui_px(14.0f) : 0.0f), y), ImVec2(trackX + trackW, y),
                        IM_COL32(120, 190, 255, 255), 2.5f);
        }

        if (options.loopRegion)
        {
            ImGui::SetCursorScreenPos(ImVec2(trackX, origin.y));
            ImGui::InvisibleButton("##region", ImVec2(trackW, regionHeight));
            const float x0 = to_x(s.loopStart), x1 = to_x(s.loopEnd);
            const bool nearStart = s.has_region() && std::abs(io.MousePos.x - x0) < 6.0f;
            const bool nearEnd = s.has_region() && std::abs(io.MousePos.x - x1) < 6.0f;
            if (ImGui::IsItemHovered())
            {
                if (nearStart || nearEnd)
                    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
                ImGui::SetTooltip("Drag to set a loop region, drag its ends to adjust\nDouble click to clear it");
            }
            if (ImGui::IsItemActivated())
            {
                const bool inside = s.has_region() && io.MousePos.x > x0 && io.MousePos.x < x1;
                region = {nearStart ? 2 : nearEnd ? 3 : inside ? 4 : 1, to_t(io.MousePos.x), s.loopStart, s.loopEnd};
            }
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            {
                s.loopStart = 0.0f;
                s.loopEnd = -1.0f;
                region = {};
                out.regionChanged = true;
            }
            if (ImGui::IsItemActive() && region.mode != 0 &&
                std::abs(ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, 0.0f).x) > drag_threshold)
            {
                targets = {0.0f, length, s.time};
                for (const TrackLane& lane : lanes)
                {
                    for (const TrackClip& c : lane.clips)
                        targets.insert(targets.end(), {c.start, c.start + c.length});
                    for (const TrackMarker& m : lane.markers)
                        targets.push_back(m.time);
                }
                const auto settle = [&](float t)
                {
                    const float shift = snapping ? snap_shift({t}) : 0.0f;
                    return snapping && guide >= 0.0f ? t + shift : snap_frame(t);
                };
                if (region.mode == 4)
                {
                    const float span = region.end - region.start;
                    const float at = std::clamp(settle(region.start + to_t(io.MousePos.x) - region.anchor), 0.0f,
                                                std::max(0.0f, length - span));
                    s.loopStart = at;
                    s.loopEnd = at + span;
                }
                else
                {
                    const float fixed = region.mode == 2 ? region.end : region.mode == 3 ? region.start : snap_frame(region.anchor);
                    const float t = settle(to_t(io.MousePos.x));
                    s.loopStart = std::min(fixed, t);
                    s.loopEnd = std::max(fixed, t);
                }
                s.loop = true;
                out.regionChanged = true;
            }
            if (ImGui::IsItemDeactivated())
                region = {};
        }

        ImGui::SetCursorScreenPos(ImVec2(trackX, origin.y + regionHeight));
        ImGui::InvisibleButton("##ruler", ImVec2(trackW, rulerHeight - regionHeight));
        if (ImGui::IsItemActive())
        {
            const float at = to_t(io.MousePos.x);
            s.time = snap_frame(at);
            if (options.snap && io.KeyShift)
            {
                const float shown = s.time;
                collect_targets({}, false);
                std::erase(targets, shown);
                const float shift = snap_shift({at});
                if (guide >= 0.0f)
                    s.time = at + shift;
            }
            out.scrubbed = true;
        }
        if (guide >= 0.0f)
            dl->AddLine(ImVec2(to_x(guide), origin.y + regionHeight), ImVec2(to_x(guide), origin.y + totalH),
                        IM_COL32(255, 220, 90, 255), 1.5f);

        const float px = to_x(std::clamp(s.time, 0.0f, length));
        dl->AddLine(ImVec2(px, origin.y + regionHeight), ImVec2(px, origin.y + totalH), IM_COL32(255, 80, 80, 255), 2.0f);
        dl->AddTriangleFilled(ImVec2(px - 5.0f, origin.y + regionHeight), ImVec2(px + 5.0f, origin.y + regionHeight),
                              ImVec2(px, origin.y + regionHeight + 7.0f), IM_COL32(255, 80, 80, 255));

        ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + totalH));
        ImGui::Dummy(ImVec2(width, 2.0f));
        ImGui::PopID();
        return out;
    }

    void zoom_canvas(CanvasView& v, float zoom, math::vec2 around)
    {
        zoom = std::clamp(zoom, 0.1f, 16.0f);
        const float ratio = zoom / v.zoom;
        v.offset = {around.x - (around.x - v.offset.x) * ratio, around.y - (around.y - v.offset.y) * ratio};
        v.zoom = zoom;
        v.fit = false;
    }

    void update_canvas(CanvasView& v, math::vec2 areaMin, math::vec2 areaMax)
    {
        const ImGuiIO& io = ImGui::GetIO();
        const ImVec2 size = io.DisplaySize;
        if (size.x <= 0.0f || size.y <= 0.0f)
            return;
        const bool free = !io.WantCaptureMouse;
        if (free && io.MouseWheel != 0.0f)
            zoom_canvas(v, v.zoom * std::pow(1.15f, io.MouseWheel), {io.MousePos.x, io.MousePos.y});
        if (free && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle)))
            v.panning = true;
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle))
            v.panning = false;
        if (v.panning && (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f) ||
                          ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 2.0f)))
        {
            v.offset = {v.offset.x + io.MouseDelta.x, v.offset.y + io.MouseDelta.y};
            v.fit = false;
        }
        if (free && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            v.fit = true;
        if (v.fit)
        {
            const float w = std::max(areaMax.x - areaMin.x, 32.0f), h = std::max(areaMax.y - areaMin.y, 32.0f);
            v.zoom = std::min(w / size.x, h / size.y);
            v.offset = {areaMin.x + (w - size.x * v.zoom) * 0.5f, areaMin.y + (h - size.y * v.zoom) * 0.5f};
        }
    }

    void draw_canvas_frame(const CanvasView& v, const char* label)
    {
        const ImVec2 size = ImGui::GetIO().DisplaySize;
        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        dl->AddRect(ImVec2(v.offset.x - 1.0f, v.offset.y - 1.0f),
                    ImVec2(v.offset.x + size.x * v.zoom + 1.0f, v.offset.y + size.y * v.zoom + 1.0f),
                    IM_COL32(255, 255, 255, 70));
        if (label)
            dl->AddText(ImVec2(v.offset.x + 2.0f, v.offset.y + size.y * v.zoom + 4.0f), IM_COL32(200, 200, 200, 160),
                        label);
    }

    math::vec2 canvas_offset_fraction(const CanvasView& v)
    {
        const ImVec2 size = ImGui::GetIO().DisplaySize;
        return {size.x > 0.0f ? v.offset.x / size.x : 0.0f, size.y > 0.0f ? v.offset.y / size.y : 0.0f};
    }

    void EditHistory::reset(std::string state)
    {
        states.clear();
        states.push_back(std::move(state));
        at = 0;
    }

    bool EditHistory::record(std::string state)
    {
        constexpr size_t max_states = 200;
        if (!states.empty() && states[at] == state)
            return false;
        if (!states.empty())
            states.resize(at + 1);
        states.push_back(std::move(state));
        if (states.size() > max_states)
            states.erase(states.begin());
        at = states.size() - 1;
        return true;
    }

    const std::string* EditHistory::undo()
    {
        if (!can_undo())
            return nullptr;
        return &states[--at];
    }

    const std::string* EditHistory::redo()
    {
        if (!can_redo())
            return nullptr;
        return &states[++at];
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
