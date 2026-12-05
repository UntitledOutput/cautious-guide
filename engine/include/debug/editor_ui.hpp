#pragma once
#include "core/types.hpp"

#include <functional>
#include <span>
#include <string>
#include <vector>

namespace debug
{
    constexpr float editor_fps = 60.0f;

    float button_width(const char* label);
    float toggle_width(const char* label);
    void same_line_if_fits(float width);
    bool combo_list(const char* label, std::string& value, const std::vector<std::string>& items,
                    const char* search = nullptr);
    bool input_string(const char* label, std::string& value, const char* hint = nullptr);

    struct TimelineState
    {
        float time = 0.0f;
        float length = 1.0f;
        bool playing = false;
        bool loop = false;
        float speed = 1.0f;
    };

    enum TimelineFlags : u32
    {
        TimelineNone = 0,
        TimelineFit = 1 << 0,
        TimelineNoLength = 1 << 1,
        TimelineNoLoop = 1 << 2,
        TimelineNoSpeed = 1 << 3
    };

    struct TimelineResult
    {
        bool scrubbed = false;
        bool stepped = false;
        bool restarted = false;
        bool fit = false;
        bool toggled = false;
    };

    bool advance_timeline(TimelineState& s, float dt);
    TimelineResult timeline_controls(TimelineState& s, u32 flags = TimelineNone);
    float timeline_window(const char* title, TimelineState& s, u32 flags, TimelineResult* result = nullptr,
                          const std::function<void()>& below = {});

    struct TrackClip
    {
        float start = 0.0f;
        float length = 0.0f;
        std::string label;
        u32 color = 0;
        bool selected = false;
    };

    struct TrackMarker
    {
        float time = 0.0f;
        std::string label;
        u32 color = 0;
        bool selected = false;
    };

    struct TrackLane
    {
        std::string name;
        std::vector<TrackClip> clips;
        std::vector<TrackMarker> markers;
        bool selected = false;
    };

    struct TrackEdit
    {
        int lane = -1;
        int clip = -1;
        int marker = -1;
        bool clicked = false;
        bool moved = false;
        bool released = false;
        float value = 0.0f;
        bool laneClicked = false;
        bool laneDoubleClicked = false;
        float laneTime = 0.0f;
        bool scrubbed = false;
    };

    TrackEdit track_view(const char* id, TimelineState& s, std::span<const TrackLane> lanes, float laneHeight = 22.0f,
                         float headerWidth = 150.0f);

    u32 track_color(int index);
}
