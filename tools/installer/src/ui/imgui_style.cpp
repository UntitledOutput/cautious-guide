#include "ui/imgui_style.hpp"

#include <imgui.h>

#include <string_view>
#include <unordered_map>

#include "embedded/embedded.hpp"
#include "fs/util.hpp"

namespace {

    ImFont* captionFont = nullptr;
    ImFont* bodyFont = nullptr;
    ImFont* subheaderFont = nullptr;
    ImFont* headerFont = nullptr;
    ImFont* displayFont = nullptr;

    struct CenterState {
        ImVec2 size{0.0f, 0.0f};
        bool measured = false;
    };

    std::unordered_map<ImGuiID, CenterState> centerStates;

    ImFont* FontFromMemory(std::string_view path, float size) {
        const auto data = embedded_file(path);
        if (data.empty())
            return nullptr;

        ImFontConfig cfg;
        cfg.FontDataOwnedByAtlas = false;
        return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(data.data()), int(data.size()), size, &cfg);
    }

    void StyledText(ImFont* font, const char* s, bool centered) {
        ImGui::PushFont(font);
        if (centered)
            ImguiExt::CenterText(s);
        ImGui::TextUnformatted(s);
        ImGui::PopFont();
    }

}

void ImguiExt::SetupImguiExt() {
    if (bodyFont)
        return;

    captionFont = FontFromMemory("fonts/ui.ttf", 14.0f);
    bodyFont = FontFromMemory("fonts/ui.ttf", 16.0f);
    subheaderFont = FontFromMemory("fonts/ui.ttf", 18.0f);
    headerFont = FontFromMemory("fonts/ui.ttf", 24.0f);
    displayFont = FontFromMemory("fonts/LieraSans-Black.ttf", 32.0f);
}

void ImguiExt::BeginCentered(const char* id, bool horizontal, bool vertical) {
    ImGui::PushID(id);
    CenterState& state = centerStates[ImGui::GetID("##center")];

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImVec2 pos = ImGui::GetCursorPos();
    if (horizontal && state.size.x < avail.x)
        pos.x += (avail.x - state.size.x) * 0.5f;
    if (vertical && state.size.y < avail.y)
        pos.y += (avail.y - state.size.y) * 0.5f;
    ImGui::SetCursorPos(pos);

    if (!state.measured)
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.0f);

    ImGui::BeginGroup();
}

void ImguiExt::EndCentered() {
    ImGui::EndGroup();

    CenterState& state = centerStates[ImGui::GetID("##center")];
    if (!state.measured)
        ImGui::PopStyleVar();

    state.size = ImGui::GetItemRectSize();
    state.measured = true;
    ImGui::PopID();
}

void ImguiExt::CenterText(const char* s) {
    const float w = ImGui::CalcTextSize(s).x;
    const float avail = ImGui::GetContentRegionAvail().x;
    if (w < avail)
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail - w) * 0.5f);
}

bool ImguiExt::CenterButton(const char* label, ImVec2 size) {

    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,   6.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,    ImVec2(4.0f, 4.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);

    const ImGuiStyle& style = ImGui::GetStyle();
    const float width = size.x > 0.0f ? size.x : ImGui::CalcTextSize(label, nullptr, true).x + style.FramePadding.x * 2.0f;
    const float avail = ImGui::GetContentRegionAvail().x;

    if (size.x >= 0.0f && width < avail)
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail - width) * 0.5f);

    const bool a = ImGui::Button(label, size);

    ImGui::PopStyleVar(3);

    return a;
}

void ImguiExt::FilePrompt(std::string s, char *buf, size_t bufLen) {
    BeginCentered(("_fprmpt"+s).c_str(),true,false);

    ImGui::InputText((s).c_str(),buf,bufLen);
    ImGui::SameLine();
    if (ImGui::Button("Find")) {
        std::string bufStr = std::string(buf);
        auto path = platform::pick_folder(bufStr);
        if (path) {
            const std::u8string _s = path.value().u8string();
            std::snprintf(buf, bufLen, "%s", reinterpret_cast<const char*>(_s.c_str()));
        }
    }

    EndCentered();
}

void ImguiExt::Caption(const char* s, bool centered) { StyledText(captionFont, s, centered); }

void ImguiExt::Body(const char* s, bool centered) { StyledText(bodyFont, s, centered); }

void ImguiExt::Subheader(const char* s, bool centered) { StyledText(subheaderFont, s, centered); }

void ImguiExt::Header(const char* s, bool centered) { StyledText(headerFont, s, centered); }

void ImguiExt::Display(const char* s, bool centered) { StyledText(displayFont, s, centered); }