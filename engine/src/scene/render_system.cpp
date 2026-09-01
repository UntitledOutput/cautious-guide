#include "scene/render_system.hpp"

#include "animation/pose.hpp"
#include "graphics/model_renderer.hpp"
#include "scene/transform.hpp"

#include <span>

namespace scene
{
    void render_models(ecs::World& world, const graphics::ModelCache& models, graphics::RenderMgr& r)
    {
        world.view<WorldTransform, ModelRenderer>().each(
            [&](ecs::Entity e, WorldTransform& wt, ModelRenderer& mr)
            {
                if (!mr.visible || mr.model == graphics::invalid_model)
                    return;

                const Pose* pose = world.try_get<Pose>(e);
                graphics::submit_model(
                    r, models.get(mr.model), wt.matrix, mr.overrides,
                    pose ? std::span<const math::mat4>(pose->nodeWorld) : std::span<const math::mat4>{}, mr.castShadow,
                    pose ? std::span<const u8>(pose->nodeVisible) : std::span<const u8>{});
            });
    }

    ecs::Entity spawn_model(ecs::World& w, graphics::ModelHandle model, const scene::Transform& t)
    {
        auto e = w.create();
        w.add<scene::Transform>(e, t);
        w.add<scene::WorldTransform>(e);
        w.add<ModelRenderer>(e, ModelRenderer{model});
        return e;
    }
}
