#include "game/scene_camera.hpp"

#include "core/engine.hpp"
#include "graphics/camera.hpp"
#include "scene/transform.hpp"

#include <cmath>
#include <vector>

namespace
{
    void finish(graphics::Camera& cam, SceneCamera& sc)
    {
        if (sc.playing || sc.anim)
            cam.fov = sc.savedFov;
        sc.playing = false;
        sc.anim = nullptr;
    }
}

void play_scene_camera(Engine& engine, const graphics::CameraAnimData& anim, float speed)
{
    auto& w = engine.world();
    std::vector<ecs::Entity> cameras;
    w.view<graphics::Camera>().each([&](ecs::Entity e, graphics::Camera&) { cameras.push_back(e); });
    for (ecs::Entity e : cameras)
    {
        SceneCamera& sc = w.contains<SceneCamera>(e) ? w.get<SceneCamera>(e) : w.add<SceneCamera>(e);
        if (!sc.anim)
            sc.savedFov = w.get<graphics::Camera>(e).fov;
        sc.anim = &anim;
        sc.frame = 0.0f;
        sc.speed = speed;
        sc.playing = true;
    }
}

void stop_scene_camera(Engine& engine)
{
    engine.world().view<graphics::Camera, SceneCamera>().each(
        [&](ecs::Entity, graphics::Camera& cam, SceneCamera& sc) { finish(cam, sc); });
}

bool scene_camera_active(Engine& engine)
{
    bool active = false;
    engine.world().view<SceneCamera>().each([&](ecs::Entity, SceneCamera& sc) { active |= sc.playing; });
    return active;
}

void apply_scene_camera(Engine& engine, float delta)
{
    using T = graphics::CameraAnimData;
    engine.world().view<scene::Transform, graphics::Camera, SceneCamera>().each(
        [&](ecs::Entity, scene::Transform& t, graphics::Camera& cam, SceneCamera& sc)
        {
            if (!sc.playing || !sc.anim)
                return;
            const T& a = *sc.anim;

            sc.frame += delta * 60.0f * sc.speed;
            const float length = float(a.frameCount);
            if (sc.frame >= length)
            {
                if (a.loop && length > 0.0f)
                    sc.frame = std::fmod(sc.frame, length);
                else
                {
                    finish(cam, sc);
                    return;
                }
            }

            const float f = sc.frame;
            const math::vec3 pos{a.sample(T::PositionX, f), a.sample(T::PositionY, f), a.sample(T::PositionZ, f)};
            const math::vec3 rot{a.sample(T::RotationX, f), a.sample(T::RotationY, f), a.sample(T::RotationZ, f)};

            math::quat q;
            if (a.euler)
                q = math::from_euler(rot);
            else
            {
                const math::vec3 forward = rot - pos;
                if (math::dot(forward, forward) < 1e-8f)
                    return;
                const math::vec3 dir = math::normalize(forward);
                q = math::look_rotation(dir, math::vec3{0, 1, 0});
                if (const float twist = a.sample(T::Twist, f); twist != 0.0f)
                    q = math::angle_axis(twist, dir) * q;
            }

            t.position = pos;
            t.rotation = q;
            cam.fov = math::degrees(a.sample(T::FieldOfView, f));
        });
}