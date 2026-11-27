#pragma once
#include <iostream>

#include "imgui_style.hpp"
#include "platform/window.hpp"


class UIScreen;
class UIWindow;

class UIWindowFactory {
public:
    template <typename T, typename... Args>
    UIWindow* createUIWindow(Args&&... args) {

        T* screen = new T(std::forward<Args>(args)...);

        std::unique_ptr<UIWindow> window = std::make_unique<UIWindow>(*screen);
        ImguiExt::SetupImguiExt();

        windows.push_back(std::move(window));
        return window.get();
    };

    void destroyUIWindow(UIWindow* window);
    void destroy();

    bool update(input::Input &input);

private:
    std::vector<std::unique_ptr<UIWindow>> windows;
};

class UIScreen {

public:
    UIScreen() {};

    virtual ~UIScreen() {};
    UIScreen(const UIScreen&) = delete;
    UIScreen& operator=(const UIScreen&) = delete;

    virtual WindowDescription window_desc() { return {}; };

    virtual void draw() = 0;
};

class UIWindow {
    public:
    UIWindow() = delete;
    explicit UIWindow(UIScreen& screen);
    ~UIWindow() = default;

    void draw();

private:
    friend UIWindowFactory;


    UIScreen* currentScreen;

    std::unique_ptr<Window> window;
};
