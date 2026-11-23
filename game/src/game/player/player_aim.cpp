#include "animation/animator.hpp"
#include "animation/pose.hpp"
#include "game/free_cam.hpp"
#include "game/game.hpp"
#include "game/map/map.hpp"
#include "game/paint.hpp"
#include "game/player/player.hpp"
#include "game/weapons/weapon_params.hpp"
#include "graphics/model_renderer.hpp"
#include "math/math.hpp"
#include "player_internal.hpp"
#include "scene/transform.hpp"
#include "scene/transform_system.hpp"

#include <algorithm>
#include <cmath>

AimRay camera_aim(Engine& engine, ecs::Entity player, float range)
{
    auto& w = engine.world();
    const auto& ct = w.get<scene::Transform>(w.view<PlayerCamera>().first());
    const auto dir = -ct.forward();
    const auto playerPos = w.get<scene::Transform>(player).position;

    const float skip = std::max(0.f, math::dot(playerPos - ct.position, dir));
    const auto origin = ct.position + dir * skip;

    physics::CastFilter filter;
    filter.ignore = player;
    if (auto hit = engine.physics().raycast(w, origin, dir, range, filter))
        return {origin, dir, hit->point};
    return {origin, dir, origin + dir * range};
}

void apply_player_aim(Engine& engine, float dt)
{
    auto& w = engine.world();
    const auto& models = engine.models();

    w.view<scene::Transform, Player>().each(
        [&](ecs::Entity e, scene::Transform& wt, Player& p)
        {
            auto* pose = w.try_get<Pose>(p.model);
            if (!pose || pose->local.empty())
                return;

            const float target = p.strafing && !p.swimming ? 1.f : 0.f;
            p.aimWeight = math::lerp(p.aimWeight, target, 1.f - std::exp(-p.aimBlendSpeed * dt));
            if (p.aimWeight < 0.001f)
                return;

            const auto aim = camera_aim(engine, e, w.get<Weapon>(p.weapon).aimRange);
            const auto shoulder = wt.position + math::vec3{0, p.aimShoulderHeight, 0};
            const auto toTarget = math::normalize(aim.target - shoulder);
            const float pitch = std::asin(math::clamp(-toTarget.y, -1.f, 1.f)) + math::radians(p.aimPitchBias);

            const auto& asset = models.get(w.get<ModelRenderer>(p.model).model);
            for (size_t i = 0; i < pose->local.size(); ++i)
            {
                auto& n = pose->local[i];
                const int parent = asset.nodes[i].parent;

                for (const auto& [name, share] : p.aimBones)
                    if (asset.nodes[i].name == name)
                    {
                        const auto parentRot =
                            parent < 0 ? math::quat::identity() : math::rotation(pose->nodeWorld[parent]);
                        const auto axis = math::rotate(math::conjugate(parentRot), math::vec3{1, 0, 0});
                        n.r = math::normalize(math::angle_axis(pitch * share * p.aimWeight, axis) * n.r);
                    }

                const math::mat4 local = math::translate(n.t) * math::to_mat4(n.r) * math::scale(n.s);
                pose->nodeWorld[i] = parent < 0 ? local : pose->nodeWorld[size_t(parent)] * local;
            }
        });
}
