#pragma once
#include "core/types.hpp"
#include "math/vector.hpp"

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
        float loopStart = 0.0f;
        float loopEnd = -1.0f;

        bool has_region() const { return loopEnd > loopStart; }
        float loop_from() const { return has_region() ? loopStart : 0.0f; }
        float loop_to() const { return has_region() ? loopEnd : length; }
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
                          const std::function<void()>& below = {}, float maxShare = 0.55f);

    struct TrackClip
    {
        float start = 0.0f;
        float length = 0.0f;
        std::string label;
        u32 color = 0;
        bool selected = false;
        bool span = false;
        bool trim = false;
        bool passive = false;
        bool openEnd = false;
        bool follows = false;
    };

    struct TrackMarker
    {
        float time = 0.0f;
        std::string label;
        u32 color = 0;
        bool selected = false;
        bool follows = false;
        bool labelIfFits = false;
    };

    struct TrackLane
    {
        std::string name;
        std::vector<TrackClip> clips;
        std::vector<TrackMarker> markers;
        bool selected = false;
        bool foldable = false;
        bool folded = false;
        bool group = false;
        int depth = 0;
    };

    struct TrackPick
    {
        int lane = -1;
        int clip = -1;
        int marker = -1;

        bool operator==(const TrackPick&) const = default;
    };

    enum class TrackPart : u8
    {
        Body,
        Start,
        End
    };

    struct TrackOptions
    {
        bool multi = false;
        bool snap = false;
        bool loopRegion = false;
        bool reorder = false;
        float snapPixels = 7.0f;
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
        bool additive = false;
        bool dragged = false;
        bool doubleClicked = false;
        TrackPart part = TrackPart::Body;
        float step = 0.0f;
        bool foldToggled = false;
        bool boxStarted = false;
        bool boxing = false;
        std::vector<TrackPick> box;
        bool regionChanged = false;
        int reorderFrom = -1;
        int reorderTo = -1;
        bool reorderNested = false;
    };

    TrackEdit track_view(const char* id, TimelineState& s, std::span<const TrackLane> lanes, float laneHeight = 22.0f,
                         float headerWidth = 150.0f, const TrackOptions& options = {});

    struct CanvasView
    {
        bool fit = true;
        float zoom = 1.0f;
        math::vec2 offset{0, 0};
        bool panning = false;
    };

    void update_canvas(CanvasView& v, math::vec2 areaMin, math::vec2 areaMax);
    void zoom_canvas(CanvasView& v, float zoom, math::vec2 around);
    void draw_canvas_frame(const CanvasView& v, const char* label = nullptr);
    math::vec2 canvas_offset_fraction(const CanvasView& v);

    class EditHistory
    {
    public:
        void reset(std::string state);
        bool record(std::string state);
        const std::string* undo();
        const std::string* redo();
        bool can_undo() const { return at > 0; }
        bool can_redo() const { return at + 1 < states.size(); }
        size_t undo_count() const { return at; }
        size_t redo_count() const { return states.empty() ? 0 : states.size() - at - 1; }
        const std::string& current() const { return states[at]; }
        bool empty() const { return states.empty(); }

    private:
        std::vector<std::string> states;
        size_t at = 0;
    };

    u32 track_color(int index);
}
