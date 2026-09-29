#include "debug/ui_style.hpp"

#include "core/types.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace
{
    constexpr float min_scale = 0.75f;
    constexpr float max_scale = 2.0f;
    constexpr const char* settings_type = "UiStyle";

    struct ThemeColor
    {
        ImGuiCol id;
        u32 rgba;
    };

    struct ThemeSizes
    {
        ImVec2 windowPadding;
        float windowRounding;
        ImVec2 framePadding;
        float frameRounding;
        ImVec2 itemSpacing;
        ImVec2 itemInnerSpacing;
        float grabRounding;
        float tabRounding;
    };

    struct Theme
    {
        const char* name;
        std::span<const ThemeColor> colors;
        std::optional<ThemeSizes> sizes;
    };

    const ThemeColor comfy_colors[] = {
        {ImGuiCol_Text, 0xffffffff}, {ImGuiCol_TextDisabled, 0xffffff5c}, {ImGuiCol_WindowBg, 0x191919ff},
        {ImGuiCol_ChildBg, 0xff000000}, {ImGuiCol_PopupBg, 0x191919ff}, {ImGuiCol_Border, 0x6c61928c},
        {ImGuiCol_BorderShadow, 0x00000000}, {ImGuiCol_FrameBg, 0x282828ff}, {ImGuiCol_FrameBgHovered, 0x616c928c},
        {ImGuiCol_FrameBgActive, 0x9e93c48c}, {ImGuiCol_TitleBg, 0x191919ff}, {ImGuiCol_TitleBgActive, 0x191919ff},
        {ImGuiCol_TitleBgCollapsed, 0x42424200}, {ImGuiCol_MenuBarBg, 0x00000000},
        {ImGuiCol_ScrollbarBg, 0x28282800}, {ImGuiCol_ScrollbarGrab, 0x282828ff},
        {ImGuiCol_ScrollbarGrabHovered, 0x3c3c3cff}, {ImGuiCol_ScrollbarGrabActive, 0x4b4b4bff},
        {ImGuiCol_CheckMark, 0xd0c5f6ff}, {ImGuiCol_SliderGrab, 0x9e93c48c},
        {ImGuiCol_SliderGrabActive, 0xd0c5f68c}, {ImGuiCol_Button, 0x9e93c48c},
        {ImGuiCol_ButtonHovered, 0xbcb1e28c}, {ImGuiCol_ButtonActive, 0xd0c5f68c}, {ImGuiCol_Header, 0x9e93c48c},
        {ImGuiCol_HeaderHovered, 0xbcb1e28c}, {ImGuiCol_HeaderActive, 0xd0c5f68c}, {ImGuiCol_Separator, 0x9e93c48c},
        {ImGuiCol_Tab, 0x9e93c48c}, {ImGuiCol_TabHovered, 0xbcb1e28c}, {ImGuiCol_TabSelected, 0xd0c5f68c},
        {ImGuiCol_TabDimmed, 0x0073ff00}
    };

    const ThemeColor deepdark_colors[] = {
        {ImGuiCol_Text, 0xffffffff}, {ImGuiCol_TextDisabled, 0x7f7f7fff}, {ImGuiCol_WindowBg, 0x191919ff},
        {ImGuiCol_ChildBg, 0x00000000}, {ImGuiCol_PopupBg, 0x303030eb}, {ImGuiCol_Border, 0x3030304a},
        {ImGuiCol_BorderShadow, 0x0000003d}, {ImGuiCol_FrameBg, 0x0c0c0c8a}, {ImGuiCol_FrameBgHovered, 0x3030308a},
        {ImGuiCol_FrameBgActive, 0x33383aff}, {ImGuiCol_TitleBg, 0x000000ff}, {ImGuiCol_TitleBgActive, 0x0f0f0fff},
        {ImGuiCol_TitleBgCollapsed, 0x000000ff}, {ImGuiCol_MenuBarBg, 0x232323ff},
        {ImGuiCol_ScrollbarBg, 0x0c0c0c8a}, {ImGuiCol_ScrollbarGrab, 0x5656568a},
        {ImGuiCol_ScrollbarGrabHovered, 0x6666668a}, {ImGuiCol_ScrollbarGrabActive, 0x8e8e8e8a},
        {ImGuiCol_CheckMark, 0x54aadbff}, {ImGuiCol_SliderGrab, 0x5656568a},
        {ImGuiCol_SliderGrabActive, 0x8e8e8e8a}, {ImGuiCol_Button, 0x0c0c0c8a},
        {ImGuiCol_ButtonHovered, 0x3030308a}, {ImGuiCol_ButtonActive, 0x33383aff}, {ImGuiCol_Header, 0x00000085},
        {ImGuiCol_HeaderHovered, 0x0000005c}, {ImGuiCol_HeaderActive, 0x33383a54}, {ImGuiCol_Separator, 0x4747474a},
        {ImGuiCol_SeparatorHovered, 0x7070704a}, {ImGuiCol_SeparatorActive, 0x667077ff}, {ImGuiCol_Tab, 0x00000085},
        {ImGuiCol_TabHovered, 0x232323ff}, {ImGuiCol_TabSelected, 0x3333335c}, {ImGuiCol_TabDimmed, 0x00000085},
        {ImGuiCol_TabDimmedSelected, 0x232323ff}
    };

    const ThemeColor moonlight_colors[] = {
        {ImGuiCol_Text, 0xffffffff}, {ImGuiCol_TextDisabled, 0x465173ff}, {ImGuiCol_WindowBg, 0x14161aff},
        {ImGuiCol_ChildBg, 0x181a1eff}, {ImGuiCol_PopupBg, 0x14161aff}, {ImGuiCol_Border, 0x282b31ff},
        {ImGuiCol_BorderShadow, 0x14161aff}, {ImGuiCol_FrameBg, 0x1d2027ff}, {ImGuiCol_FrameBgHovered, 0x282b31ff},
        {ImGuiCol_FrameBgActive, 0x282b31ff}, {ImGuiCol_TitleBg, 0x0c0e12ff}, {ImGuiCol_TitleBgActive, 0x0c0e12ff},
        {ImGuiCol_TitleBgCollapsed, 0x14161aff}, {ImGuiCol_MenuBarBg, 0x191b1fff},
        {ImGuiCol_ScrollbarBg, 0x0c0e12ff}, {ImGuiCol_ScrollbarGrab, 0x1e2226ff},
        {ImGuiCol_ScrollbarGrabHovered, 0x282b31ff}, {ImGuiCol_ScrollbarGrabActive, 0x1e2226ff},
        {ImGuiCol_CheckMark, 0xf8ff7fff}, {ImGuiCol_SliderGrab, 0xf8ff7fff},
        {ImGuiCol_SliderGrabActive, 0xffcb7fff}, {ImGuiCol_Button, 0x1e2226ff},
        {ImGuiCol_ButtonHovered, 0x2e3032ff}, {ImGuiCol_ButtonActive, 0x272727ff}, {ImGuiCol_Header, 0x242a35ff},
        {ImGuiCol_HeaderHovered, 0x1b1b1bff}, {ImGuiCol_HeaderActive, 0x14161aff}, {ImGuiCol_Separator, 0x212631ff},
        {ImGuiCol_SeparatorHovered, 0x282f40ff}, {ImGuiCol_SeparatorActive, 0x282f40ff}, {ImGuiCol_Tab, 0x14161aff},
        {ImGuiCol_TabHovered, 0x1e2226ff}, {ImGuiCol_TabSelected, 0x1e2226ff}, {ImGuiCol_TabDimmed, 0x14161aff}
    };

    const Theme themes[] = {
        {"ImGui Dark", {}, {}},
        {"Comfy",
         comfy_colors,
         ThemeSizes{{8.0f, 8.0f}, 10.0f, {5.0f, 3.5f}, 5.0f, {5.0f, 4.0f}, {5.0f, 5.0f}, 5.0f, 5.0f}},
        {"Deep Dark",
         deepdark_colors,
         ThemeSizes{{8.0f, 8.0f}, 7.0f, {5.0f, 2.0f}, 3.0f, {6.0f, 6.0f}, {6.0f, 6.0f}, 3.0f, 4.0f}},
        {"Moonlight",
         moonlight_colors,
         ThemeSizes{{12.0f, 12.0f}, 11.5f, {10.0f, 3.4f}, 11.9f, {4.3f, 5.5f}, {7.1f, 1.8f}, 20.0f, 0.0f}},
    };

    int selected = 1;
    float scale = 1.0f;
    float editedScale = 1.0f;
    bool editingScale = false;
    const ImGuiContext* appliedContext = nullptr;
    bool dirty = true;

    ImVec4 unpack(u32 c)
    {
        return {float(c >> 24 & 255) / 255.0f, float(c >> 16 & 255) / 255.0f, float(c >> 8 & 255) / 255.0f,
                float(c & 255) / 255.0f};
    }

    void apply()
    {
        const Theme& theme = themes[selected];
        ImGuiStyle style;
        const ImGuiStyle& current = ImGui::GetStyle();
        style.FontSizeBase = current.FontSizeBase;
        style.FontScaleDpi = current.FontScaleDpi;
        ImGui::StyleColorsDark(&style);
        for (const ThemeColor& c : theme.colors)
            style.Colors[c.id] = unpack(c.rgba);
        if (theme.sizes)
        {
            style.WindowPadding = theme.sizes->windowPadding;
            style.WindowRounding = theme.sizes->windowRounding;
            style.FramePadding = theme.sizes->framePadding;
            style.FrameRounding = theme.sizes->frameRounding;
            style.ItemSpacing = theme.sizes->itemSpacing;
            style.ItemInnerSpacing = theme.sizes->itemInnerSpacing;
            style.GrabRounding = theme.sizes->grabRounding;
            style.TabRounding = theme.sizes->tabRounding;
        }
        style.ScaleAllSizes(scale);
        style.FontScaleMain = scale;
        ImGui::GetStyle() = style;
    }

    void changed()
    {
        dirty = true;
        ImGui::MarkIniSettingsDirty();
    }

    void* open_settings(ImGuiContext*, ImGuiSettingsHandler*, const char*) { return &selected; }

    void read_setting(ImGuiContext*, ImGuiSettingsHandler*, void*, const char* line)
    {
        const std::string_view text = line;
        float value = 0.0f;
        if (text.starts_with("Style="))
            debug::set_ui_style(text.substr(6));
        else if (std::sscanf(line, "Scale=%f", &value) == 1)
            debug::set_ui_scale(value);
    }

    void write_settings(ImGuiContext*, ImGuiSettingsHandler*, ImGuiTextBuffer* out)
    {
        out->appendf("[%s][Main]\nStyle=%s\nScale=%.2f\n\n", settings_type, themes[selected].name, scale);
    }

    std::array<u8, 256> linear_table()
    {
        std::array<u8, 256> table{};
        for (size_t i = 0; i < table.size(); ++i)
        {
            const float c = float(i) / 255.0f;
            const float l = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
            table[i] = u8(std::lround(l * 255.0f));
        }
        return table;
    }
}

void debug::prepare_ui_style()
{
    const ImGuiContext* context = ImGui::GetCurrentContext();
    if (!ImGui::FindSettingsHandler(settings_type))
    {
        ImGuiSettingsHandler handler;
        handler.TypeName = settings_type;
        handler.TypeHash = ImHashStr(settings_type);
        handler.ReadOpenFn = open_settings;
        handler.ReadLineFn = read_setting;
        handler.WriteAllFn = write_settings;
        ImGui::AddSettingsHandler(&handler);
    }
    if (!dirty && appliedContext == context)
        return;
    apply();
    dirty = false;
    appliedContext = context;
}

bool debug::set_ui_style(std::string_view name)
{
    for (size_t i = 0; i < std::size(themes); ++i)
        if (name == themes[i].name)
        {
            selected = int(i);
            changed();
            return true;
        }
    return false;
}

std::string debug::ui_style() { return themes[selected].name; }

void debug::set_ui_scale(float value)
{
    if (!std::isfinite(value))
        return;
    scale = std::clamp(value, min_scale, max_scale);
    changed();
}

float debug::ui_scale() { return scale; }

float debug::ui_px(float pixels) { return pixels * scale; }

float debug::panel_width(float share, float low, float high)
{
    const float view = ImGui::GetMainViewport()->Size.x;
    const float width = std::clamp(view * share * scale, low * scale, high * scale);
    return scale > 1.0f ? std::min(width, std::max(view * 0.48f, low)) : width;
}

void debug::draw_ui_style_picker()
{
    ImGui::SetNextItemWidth(ui_px(160.0f));
    if (ImGui::BeginCombo("Style", themes[selected].name))
    {
        for (size_t i = 0; i < std::size(themes); ++i)
            if (ImGui::Selectable(themes[i].name, selected == int(i)))
            {
                selected = int(i);
                changed();
            }
        ImGui::EndCombo();
    }

    if (!editingScale)
        editedScale = scale;
    float percent = editedScale * 100.0f;
    ImGui::SetNextItemWidth(ui_px(160.0f));
    if (ImGui::SliderFloat("UI scale", &percent, min_scale * 100.0f, max_scale * 100.0f, "%.0f%%",
                           ImGuiSliderFlags_AlwaysClamp))
        editedScale = std::round(percent / 5.0f) * 0.05f;
    editingScale = ImGui::IsItemActive();
    if (ImGui::IsItemDeactivatedAfterEdit())
        set_ui_scale(editedScale);
}

void debug::linearize_ui(ImDrawData& data)
{
    static const std::array<u8, 256> table = linear_table();
    for (ImDrawList* list : data.CmdLists)
        for (ImDrawVert& v : list->VtxBuffer)
        {
            const auto channel = [&](int shift) { return ImU32(table[v.col >> shift & 255]) << shift; };
            v.col = channel(IM_COL32_R_SHIFT) | channel(IM_COL32_G_SHIFT) | channel(IM_COL32_B_SHIFT) |
                    (v.col & IM_COL32_A_MASK);
        }
}
