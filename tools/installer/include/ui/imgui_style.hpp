#pragma once
#include <imgui.h>

namespace ImguiExt {

    void SetupImguiExt();

    void BeginCentered(const char* id, bool horizontal = true, bool vertical = true);
    void EndCentered();

    void CenterText(const char* s);
    bool CenterButton(const char* label, ImVec2 size = ImVec2(0.0f, 0.0f));

    void FilePrompt(std::string s, char* buf,size_t buflen);

    void Caption(const char* s, bool centered = false);
    void Body(const char* s, bool centered = false);
    void Subheader(const char* s, bool centered = false);
    void Header(const char* s, bool centered = false);
    void Display(const char* s, bool centered = false);

}
