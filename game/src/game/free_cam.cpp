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
#include <atomic>
#include <cstddef>
#include <cstring>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "game/splat_dev_bridge.hpp"

namespace
{
    struct CemuBridge
    {
        HANDLE mapping = nullptr;
        const SplatDevBridge* view = nullptr;

        void close()
        {
            if (view)
                UnmapViewOfFile(view);
            if (mapping)
                CloseHandle(mapping);
            view = nullptr;
            mapping = nullptr;
        }

        bool open()
        {
            if (view)
                return true;
            mapping = OpenFileMappingW(FILE_MAP_READ, FALSE, SPDB_MAPPING_NAME_W);
            if (!mapping)
                return false;
            view = static_cast<const SplatDevBridge*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(SplatDevBridge)));
            if (!view || std::memcmp(view->magic, "SPDB", 4) != 0 || view->version != SPDB_VERSION ||
                view->struct_size != sizeof(SplatDevBridge))
            {
                close();
                return false;
            }
            return true;
        }

        bool read(SplatDevBridge& out)
        {
            if (!open())
                return false;
            for (int tries = 0; tries < 64; ++tries)
            {
                const uint32_t s1 = view->seq;
                if (s1 & 1u)
                    continue;
                std::atomic_thread_fence(std::memory_order_acquire);
                std::memcpy(&out, static_cast<const void*>(view), offsetof(SplatDevBridge, control));
                std::atomic_thread_fence(std::memory_order_acquire);
                if (view->seq == s1)
                    return true;
            }
            return false;
        }
    };

    CemuBridge& cemu_bridge()
    {
        static CemuBridge b;
        return b;
    }
}
#endif

void free_cam(Engine& engine, float dt)
{
    engine.world().view<scene::Transform, FreeCam>().each(
        [&](ecs::Entity e, scene::Transform& wt, FreeCam& _cam)
        {
            #ifdef _WIN32
            if (_cam.followCemu)
            {
                SplatDevBridge snap;
                _cam.cemuConnected = cemu_bridge().read(snap) && snap.camera.valid;
                if (_cam.cemuConnected)
                {
                    const math::vec3 pos{snap.camera.position.x, snap.camera.position.y, snap.camera.position.z};
                    const math::vec3 look{snap.camera.look_at.x, snap.camera.look_at.y, snap.camera.look_at.z};
                    wt.position = pos;
                    wt.rotation = math::look_rotation(math::normalize(look - pos), math::vec3{0, 1, 0});
                    if (auto* gc = engine.world().try_get<graphics::Camera>(e))
                    {
                        gc->fov = snap.camera.fov_deg;
                        gc->z_near = snap.camera.near_z;
                        gc->z_far = snap.camera.far_z;
                    }
                    if (_cam.mirrorPlayer && snap.player.valid)
                        if (const auto* pc = engine.world().try_get<PlayerCamera>(e))
                            if (auto* pt = engine.world().try_get<scene::Transform>(pc->player))
                                pt->position = {snap.player.camera_target.x, snap.player.camera_target.y,
                                                snap.player.camera_target.z};
                }
                return;
            }
#endif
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
