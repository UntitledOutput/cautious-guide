#include "graphics/camera.hpp"

#include "core/engine.hpp"
#include "graphics/model.hpp"
#include "scene/transform.hpp"

void graphics::update_camera(Engine& engine)
{
    engine.world().view<scene::Transform, Camera>().each(
        [&](ecs::Entity e, scene::Transform& wt, Camera& _cam)
        {
            auto position = wt.position;
            auto aspect = engine.window().framebuffer_width() / float(engine.window().framebuffer_height());

            auto cam = CameraData{};
            cam.view = math::inverse_affine(math::translate(position) * math::to_mat4(wt.rotation));
            cam.projection = math::perspective(math::radians(_cam.fov), float(aspect), _cam.z_near, _cam.z_far);
            cam.viewProjection = cam.projection * cam.view;
            cam.position = {position.x, position.y, position.z, 1.0f};

            engine.renderer().set_camera(cam);
        });
}
