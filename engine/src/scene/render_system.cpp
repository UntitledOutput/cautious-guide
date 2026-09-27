#include "scene/render_system.hpp"

#include "animation/pose.hpp"
#include "graphics/model_renderer.hpp"
#include "scene/transform.hpp"

#include <algorithm>
#include <span>

namespace
{
    bool model_visible(const graphics::RenderMgr& r, const graphics::Frustum& frustum,
                       const graphics::ModelAsset& model, const math::mat4& world, const Pose* pose)
    {
        if (!model.bounded)
            return true;
        if (!pose || pose->nodeWorld.empty())
            return r.box_visible(frustum, world, model.boundsMin, model.boundsMax);

        const math::vec4 first = pose->nodeWorld.front()[3];
        math::vec3 lo{first.x, first.y, first.z}, hi = lo;
        for (const math::mat4& node : pose->nodeWorld)
        {
            const math::vec4& p = node[3];
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
            hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        }
        const float reach = math::length(model.boundsMax - model.boundsMin);
        const math::vec3 pad{reach, reach, reach};
        return r.box_visible(frustum, world, lo - pad, hi + pad);
    }
}

namespace scene
{
    void render_models(ecs::World& world, const graphics::ModelCache& models, graphics::RenderMgr& r,
                       bool cull)
    {
        const graphics::Frustum frustum = r.cull_frustum();
        world.view<WorldTransform, ModelRenderer>().each(
            [&](ecs::Entity e, WorldTransform& wt, ModelRenderer& mr)
            {
                if (!mr.visible || mr.model == graphics::invalid_model || (r.shadow_pass() && !mr.castShadow))
                    return;

                const Pose* pose = world.try_get<Pose>(e);
                if (cull && !model_visible(r, frustum, models.get(mr.model), wt.matrix, pose))
                    return;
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
