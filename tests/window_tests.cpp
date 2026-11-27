#include "core/engine.hpp"
#include "core/game_ctrl.hpp"

#include <doctest/doctest.h>
#include <imgui.h>
#include <SDL.h>

#include <array>
#include <cstdlib>
#include <string>
#include <vector>

namespace
{
    bool window_tests_enabled()
    {
        const char* v = std::getenv("GAMBIT_WINDOW_TESTS");
        return v && std::string(v) == "1";
    }

    class SmokeGame final : public GameCtrl
    {
    public:
        void on_update(Engine& engine, double) override
        {
            ImGui::Begin("rhi smoke test");
            ImGui::Text("frame %d", frame);
            ImGui::End();

            if (frame == 10)
            {
                std::vector<byte> px(4 * 4 * 4);
                readOk = engine.renderer().read_backbuffer_scaled(4, 4, px);
                std::copy(px.begin(), px.begin() + 4, clearPixel.begin());
            }
            if (frame == 20)
                SDL_SetWindowSize(engine.window().get_handle(), 640, 360);
            if (frame == 40)
            {
                resizedWidth = engine.window().framebuffer_width();
                std::vector<byte> px(4 * 4 * 4);
                resizedReadOk = engine.renderer().read_backbuffer_scaled(4, 4, px);
            }
            if (++frame >= 60)
                engine.quit();
        }

        int frame = 0;
        bool readOk = false;
        bool resizedReadOk = false;
        int resizedWidth = 0;
        std::array<byte, 4> clearPixel{};
    };
}

TEST_CASE("engine: window, swapchain, imgui and resize")
{
    if (!window_tests_enabled())
        return;

    EngineConfiguration cfg;
    cfg.window.title = "rhi smoke test";
    cfg.window.width = 320;
    cfg.window.height = 180;
    if (const char* r = std::getenv("GAMBIT_TEST_GPU"))
        cfg.renderer.gpuPreference = std::atoi(r);

    Engine engine(std::move(cfg));
    SmokeGame game;
    CHECK(engine.start(game) == 0);

    CHECK(game.frame == 60);
    CHECK(game.readOk);
    CHECK(int(game.clearPixel[0]) == doctest::Approx(89).epsilon(0.05));
    CHECK(int(game.clearPixel[1]) == doctest::Approx(89).epsilon(0.05));
    CHECK(int(game.clearPixel[2]) == doctest::Approx(97).epsilon(0.05));
    CHECK(game.clearPixel[3] == 255);
    CHECK(game.resizedReadOk);
    CHECK(game.resizedWidth > 0);
}
