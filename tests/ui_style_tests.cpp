#include "debug/ui_style.hpp"

#include <doctest/doctest.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <string>

TEST_CASE("ui style and scale apply and survive the settings file")
{
    ImGuiContext* previous = ImGui::GetCurrentContext();
    ImGuiContext* context = ImGui::CreateContext();
    ImGui::SetCurrentContext(context);
    ImGui::GetIO().IniFilename = nullptr;
    const std::string style = debug::ui_style();
    const float scale = debug::ui_scale();
    CHECK(style == "Comfy");

    debug::prepare_ui_style();
    const float padding = ImGui::GetStyle().WindowPadding.x;

    CHECK(debug::set_ui_style("Moonlight"));
    CHECK_FALSE(debug::set_ui_style("Missing"));
    debug::set_ui_scale(1.5f);
    debug::prepare_ui_style();
    CHECK(ImGui::GetStyle().FontScaleMain == doctest::Approx(1.5f));
    CHECK(ImGui::GetStyle().WindowPadding.x == doctest::Approx(18.0f));

    const std::string saved = ImGui::SaveIniSettingsToMemory();
    debug::set_ui_style("Comfy");
    debug::set_ui_scale(1.0f);
    debug::prepare_ui_style();
    CHECK(ImGui::GetStyle().WindowPadding.x == doctest::Approx(padding));

    ImGui::LoadIniSettingsFromMemory(saved.c_str(), saved.size());
    CHECK(debug::ui_style() == "Moonlight");
    CHECK(debug::ui_scale() == doctest::Approx(1.5f));

    debug::set_ui_scale(9.0f);
    CHECK(debug::ui_scale() == doctest::Approx(2.0f));

    debug::set_ui_style(style);
    debug::set_ui_scale(scale);
    ImGui::DestroyContext(context);
    ImGui::SetCurrentContext(previous);
}

TEST_CASE("ui style picker changes the style and applies the scale on release")
{
    ImGuiContext* previous = ImGui::GetCurrentContext();
    ImGuiContext* context = ImGui::CreateContext();
    ImGui::SetCurrentContext(context);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1280.0f, 720.0f};
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    debug::set_ui_style("Comfy");
    debug::set_ui_scale(1.0f);

    ImRect slider;
    const auto frame = [&]
    {
        debug::prepare_ui_style();
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({100.0f, 100.0f});
        ImGui::SetNextWindowSize({400.0f, 200.0f});
        ImGui::Begin("picker", nullptr, ImGuiWindowFlags_NoTitleBar);
        debug::draw_ui_style_picker();
        slider = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
        ImGui::End();
        ImGui::Render();
    };
    const auto move = [&](float x, float y)
    {
        io.AddMousePosEvent(x, y);
        frame();
    };
    const auto button = [&](bool down)
    {
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, down);
        frame();
    };
    frame();
    frame();

    const float y = (slider.Min.y + slider.Max.y) * 0.5f;
    move(slider.Min.x + 40.0f, y);
    button(true);
    move(slider.Min.x + 155.0f, y);
    CHECK(debug::ui_scale() == doctest::Approx(1.0f));
    button(false);
    CHECK(debug::ui_scale() == doctest::Approx(2.0f));

    debug::set_ui_scale(1.0f);
    frame();
    frame();
    move(slider.Min.x + 20.0f, slider.Min.y - 14.0f);
    button(true);
    button(false);
    frame();
    REQUIRE(context->OpenPopupStack.Size == 1);
    const ImGuiWindow* popup = context->OpenPopupStack[0].Window;
    REQUIRE(popup);
    move(popup->Pos.x + 30.0f, popup->Pos.y + popup->Size.y - 14.0f);
    button(true);
    button(false);
    CHECK(debug::ui_style() == "Moonlight");

    debug::set_ui_style("Comfy");
    debug::set_ui_scale(1.0f);
    ImGui::DestroyContext(context);
    ImGui::SetCurrentContext(previous);
}
