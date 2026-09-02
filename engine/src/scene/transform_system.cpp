#include "scene/transform_system.hpp"

#include "animation/animator.hpp"
#include "animation/pose.hpp"
#include "graphics/model_renderer.hpp"
#include "scene/hierarchy.hpp"
#include "scene/transform.hpp"

#include <cstdint>
#include <string_view>

namespace scene
{
    math::mat4 node_matrix(ecs::World& w, const graphics::ModelCache& models, ecs::Entity e, u32 node)
    {
        if (const Pose* p = w.try_get<Pose>(e); p && node < p->nodeWorld.size())
            return p->nodeWorld[node];
        if (const ModelRenderer* mr = w.try_get<ModelRenderer>(e); mr && mr->model != graphics::invalid_model)
        {
            const auto& asset = models.get(mr->model);
            if (node < asset.restWorld.size())
                return asset.restWorld[node];
        }
        return math::mat4::identity();
    }

    namespace
    {
        math::mat4 local_matrix(ecs::World& w, ecs::Entity e, const Transform& t, float alpha)
        {
            const Interpolated* i = alpha < 1.0f ? w.try_get<Interpolated>(e) : nullptr;
            if (!i || !i->primed)
                return t.matrix();

            const math::vec3 position = math::lerp(i->previousPosition, t.position, alpha);
            const math::quat rotation = math::slerp(i->previousRotation, t.rotation, alpha);
            return math::translate(position) * math::to_mat4(rotation) * math::scale(t.scale);
        }
    }

    void propagate(ecs::World& w, const graphics::ModelCache& models, ecs::Entity e, const math::mat4& parentWorld,
                   float alpha)
    {
        const Transform* t = w.try_get<Transform>(e);
        const math::mat4 world = t ? parentWorld * local_matrix(w, e, *t, alpha) : parentWorld;

        if (auto* wt = w.try_get<WorldTransform>(e))
            wt->matrix = world;

        const Hierarchy* h = w.try_get<Hierarchy>(e);
        if (!h)
            return;

        for (ecs::Entity c = h->firstChild; c != ecs::null_entity; c = w.get<Hierarchy>(c).nextSibling)
        {
            const u32 node = w.get<Hierarchy>(c).parentNode;
            const math::mat4 base = node == UINT32_MAX ? world : world * node_matrix(w, models, e, node);
            propagate(w, models, c, base, alpha);
        }
    }

    void update_world_transforms(ecs::World& w, const graphics::ModelCache& models, float alpha)
    {
        w.view<Transform>().each(
            [&](ecs::Entity e, Transform&)
            {
                const Hierarchy* h = w.try_get<Hierarchy>(e);
                if (h && h->parent != ecs::null_entity)
                    return;

                propagate(w, models, e, math::mat4::identity(), alpha);
            });
    }

    void store_previous_transforms(ecs::World& w)
    {
        w.view<Transform, Interpolated>().each(
            [](ecs::Entity, Transform& t, Interpolated& i)
            {
                i.previousPosition = t.position;
                i.previousRotation = t.rotation;
                i.primed = true;
            });
    }

    void snap_interpolation(ecs::World& w, ecs::Entity e)
    {
        if (Interpolated* i = w.try_get<Interpolated>(e))
            i->primed = false;
    }

    math::vec3 interpolated_position(ecs::World& w, ecs::Entity e, float alpha)
    {
        const Transform* t = w.try_get<Transform>(e);
        if (!t)
            return {};
        const Interpolated* i = w.try_get<Interpolated>(e);
        if (!i || !i->primed || alpha >= 1.0f)
            return t->position;
        return math::lerp(i->previousPosition, t->position, alpha);
    }

    u32 find_node(const graphics::ModelCache& models, graphics::ModelHandle model, std::string_view name)
    {
        const auto& nodes = models.get(model).nodes;
        for (u32 i = 0; i < nodes.size(); ++i)
            if (nodes[i].name == name)
                return i;
        return UINT32_MAX;
    }

    math::mat4 node_world_matrix(ecs::World& w, const graphics::ModelCache& models, ecs::Entity e, u32 node)
    {
        const auto* wt = w.try_get<WorldTransform>(e);
        const math::mat4 entityWorld =
            wt ? wt->matrix : (w.contains<Transform>(e) ? w.get<Transform>(e).matrix() : math::mat4::identity());
        return entityWorld * node_matrix(w, models, e, node);
    }
}
