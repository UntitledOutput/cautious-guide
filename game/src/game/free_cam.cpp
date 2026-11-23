#include "game/free_cam.hpp"

#include "animation/animation_system.hpp"
#include "animation/animator.hpp"
#include "animation/pose.hpp"
#include "core/engine.hpp"
#include "core/strings.hpp"
#include "debug/debug_ui.hpp"
#include "formats/bfres/bfres_file.hpp"
#include "formats/sarc.hpp"
#include "fx/particle.hpp"
#include "game/free_cam.hpp"
#include "game/game.hpp"
#include "game/map/map.hpp"
#include "game/paint.hpp"
#include "game/player/player.hpp"
#include "game/states/game_state.hpp"
#include "game/weapons/weapon_params.hpp"
#include "graphics/camera.hpp"
#include "graphics/primitive.hpp"
#include "physics/world.hpp"
#include "scene/hierarchy.hpp"
#include "scene/render_system.hpp"
#include "scene/transform_system.hpp"

#include <imgui.h>
#include <SDL.h>

#include <algorithm>

void free_cam(Engine& engine, float dt)
{
    engine.world().view<scene::Transform, FreeCam>().each(
        [&](ecs::Entity e, scene::Transform& wt, FreeCam& _cam)
        {
            auto& in = engine.input();

            bool wantLook = in.mouse_down(SDL_BUTTON_RIGHT);
            if (wantLook != _cam.looking)
            {
                in.set_mouse_captured(wantLook);
                _cam.looking = wantLook;
            }

            auto euler = math::to_euler(wt.rotation);

            if (_cam.looking)
            {
                euler.y -= in.mouse_delta().x * _cam.sensitivity;
                euler.x -= in.mouse_delta().y * _cam.sensitivity;
                euler.x = std::clamp(euler.x, -1.55f, 1.55f);
            }
            wt.rotation = math::from_euler(euler);

            auto rot = wt.rotation;
            auto forward = math::rotate(rot, math::vec3{0.0f, 0.0f, -1.0f});
            auto right = math::rotate(rot, math::vec3{1.0f, 0.0f, 0.0f});

            auto move = math::vec3{};

            auto moveAxis = engine.actions().axis2(engine.actions().find("move"));

            move += forward * moveAxis.y;
            move += right * moveAxis.x;

            if (in.key_down(SDL_SCANCODE_E))
                move.y += 1.0f;
            if (in.key_down(SDL_SCANCODE_Q))
                move.y -= 1.0f;

            if (dot(move, move) > 0.0f)
            {
                float s = _cam.speed * (in.key_down(SDL_SCANCODE_LSHIFT) ? 4.0f : 1.0f);
                wt.position += normalize(move) * s * dt;
            }
        });
}
