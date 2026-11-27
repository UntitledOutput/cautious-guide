#include "ui/ui.hpp"

#include <imgui.h>


UIWindow::UIWindow(UIScreen &screen) {
    currentScreen = &screen;

    WindowDescription desc = currentScreen->window_desc();
    desc.api = WindowApi::SdlRenderer;
    window = std::make_unique<Window>(desc);
}

void UIWindow::draw() {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::SetNextWindowViewport(vp->ID);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);

    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                       ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;

    ImGui::Begin("##root", nullptr, flags);
    ImGui::PopStyleVar(2);

    currentScreen->draw();

    ImGui::End();
}

void UIWindowFactory::destroyUIWindow(UIWindow *window) {
    delete window;
}

void UIWindowFactory::destroy() {
    windows.clear();
}

bool UIWindowFactory::update(input::Input &input) {
    for (auto& ui_window : windows) {

        auto& _window = ui_window->window;

        _window->poll_events(input);

        if (_window->should_close())
            return false;
        ui_window->draw();

        _window->render_ui();

        _window->present();
    }

    return true;
}

