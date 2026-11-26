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
#include "scene/transform.hpp"
#include "scene/transform_system.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

void apply_player_hair(Engine& engine, float dt)
{
    auto& w = engine.world();
    const auto& models = engine.models();
    w.view<scene::Transform, Player>().each(
        [&](ecs::Entity, scene::Transform& wt, Player& p)
        {
            auto& hair = p.hair;
            auto* pose = w.try_get<Pose>(p.model);
            if (!pose || !hair.enabled || p.squidShown)
            {
                for (auto& c : hair.chains)
                    c.initialized = false;
                return;
            }
            const auto& asset = models.get(w.get<ModelRenderer>(p.model).model);

            const auto rebuild = [&](const std::vector<int>& nodes)
            {
                for (int i : nodes)
                {
                    const auto& n = pose->local[size_t(i)];
                    const int parent = asset.nodes[size_t(i)].parent;
                    const math::mat4 local = math::translate(n.t) * math::to_mat4(n.r) * math::scale(n.s);
                    pose->nodeWorld[size_t(i)] = parent < 0 ? local : pose->nodeWorld[size_t(parent)] * local;
                }
            };
            const auto at = [&](int i)
            { return math::transform_point(pose->nodeWorld[size_t(i)], math::vec3{0, 0, 0}); };

            const math::mat4 toWorld = wt.matrix() * w.get<scene::Transform>(p.model).matrix();
            const math::mat4 toModel = math::inverse(toWorld);

            const char* sides[2] = {"_L", "_R"};
            for (int s = 0; s < 2; ++s)
            {
                auto& c = hair.chains[size_t(s)];
                if (!c.searched)
                {
                    c.searched = true;
                    for (int k = 0; k < 4; ++k)
                    {
                        const std::string wanted = "Hair" + std::to_string(k + 1) + sides[s];
                        for (size_t i = 0; i < asset.nodes.size(); ++i)
                            if (asset.nodes[i].name == wanted)
                                c.nodes[size_t(k)] = int(i);
                    }
                    if (c.nodes[0] >= 0)
                    {
                        std::vector<bool> inside(asset.nodes.size(), false);
                        for (size_t i = 0; i < asset.nodes.size(); ++i)
                        {
                            const int parent = asset.nodes[i].parent;
                            const bool chainNode = std::find(c.nodes.begin(), c.nodes.end(), int(i)) != c.nodes.end();
                            inside[i] = chainNode || (parent >= 0 && inside[size_t(parent)]);
                            if (inside[i])
                                c.subtree.push_back(int(i));
                        }
                    }
                }
                if (c.nodes[3] < 0 || c.subtree.empty())
                    continue;

                std::array<math::vec3, 4> anim;
                std::array<float, 4> len{};
                for (int k = 0; k < 4; ++k)
                    anim[size_t(k)] = math::transform_point(toWorld, at(c.nodes[size_t(k)]));
                for (int k = 1; k < 4; ++k)
                    len[size_t(k)] = math::length(anim[size_t(k)] - anim[size_t(k - 1)]);

                if (!c.initialized || math::length(c.pos[0] - anim[0]) > hair.teleportDistance)
                {
                    c.pos = anim;
                    c.prev = anim;
                    c.initialized = true;
                }

                float remaining = std::min(dt, 0.25f);
                while (remaining > 1e-5f)
                {
                    const float h = std::min(remaining, hair.maxStep);
                    remaining -= h;
                    const float keep = std::pow(hair.damping, h * 60.0f);
                    const float pull = 1.0f - std::exp(-hair.stiffness * h);

                    c.pos[0] = anim[0];
                    c.prev[0] = anim[0];
                    for (size_t k = 1; k < 4; ++k)
                    {
                        const math::vec3 v = (c.pos[k] - c.prev[k]) * keep;
                        c.prev[k] = c.pos[k];
                        c.pos[k] = c.pos[k] + v + math::vec3{0, -hair.gravity * h * h, 0};
                        c.pos[k] = c.pos[k] + (anim[k] - c.pos[k]) * pull;
                    }
                    for (size_t k = 1; k < 4; ++k)
                    {
                        const math::vec3 d = c.pos[k] - c.pos[k - 1];
                        const float l = math::length(d);
                        if (l > 1e-5f)
                            c.pos[k] = c.pos[k - 1] + d * (len[k] / l);
                    }
                }

                for (size_t k = 0; k < 3; ++k)
                {
                    const int node = c.nodes[k];
                    const math::vec3 from = at(node);
                    const math::vec3 cur = at(c.nodes[k + 1]) - from;
                    const math::vec3 want = math::transform_point(toModel, c.pos[k + 1]) - from;
                    if (math::length(cur) < 1e-5f || math::length(want) < 1e-5f)
                        continue;

                    const math::quat delta = math::from_to(math::normalize(cur), math::normalize(want));
                    const int parent = asset.nodes[size_t(node)].parent;
                    const math::quat parentRot =
                        parent < 0 ? math::quat::identity() : math::rotation(pose->nodeWorld[size_t(parent)]);
                    auto& n = pose->local[size_t(node)];
                    n.r = math::normalize(math::conjugate(parentRot) * delta * parentRot * n.r);
                    rebuild(c.subtree);
                }
            }
        });
}

void update_player_materials(Engine& engine, SplatGame& game)
{
    auto& w = engine.world();
    auto& r = engine.renderer();
    w.view<Player, fx::PaintProbe>().each(
        [&](ecs::Entity, Player& p, fx::PaintProbe& probe)
        {
            const int team = w.get<InkEmitter>(w.get<Weapon>(p.weapon).paintEmitter).color;
            const math::vec4 tc = game.paint->paintColors[team];
            const int enemy = team == 0 ? 1 : 0;
            p.stainColor = game.paint->paintColors[enemy];

            math::vec4 indirect{0, 0, 0, 0};
            if (probe.result.hit && probe.result.team >= 0)
            {
                const math::vec4 c = game.paint->paintColors[probe.result.team];
                indirect = {c.x, c.y, c.z, probe.result.coverage};
            }

            std::vector<ecs::Entity> parts = p.outfit;
            parts.push_back(p.model);
            if (p.squid != ecs::null_entity)
                parts.push_back(p.squid);

            if (p.hlf != ecs::null_entity)
                parts.push_back(p.hlf);

            for (ecs::Entity e : parts)
            {
                const ModelRenderer* mr = w.try_get<ModelRenderer>(e);
                if (!mr)
                    continue;
                for (graphics::MaterialHandle m : mr->overrides)
                {
                    if (m == graphics::invalid_material)
                        continue;
                    r.set_material_param(m, "team_color", math::vec3{tc.x, tc.y, tc.z});
                    r.set_material_param(m, "paint_indirect_color", indirect);
                    r.set_material_param(m, "use_chara_ambient", 1);
                    r.set_material_param(m, "two_color_complement_color",
                                         math::vec3{p.stainColor.x, p.stainColor.y, p.stainColor.z});
                    r.set_material_param(m, "two_color_complement_paint_intensity", p.stainAmount);
                }
            }
        });
}

void update_player_stain(Engine& engine, float dt)
{
    engine.world().view<Player>().each(
        [&](ecs::Entity, Player& p)
        {
            if (p.stainAmount > 0.0f && p.stainFadeTime > 0.0f)
                p.stainAmount = std::max(0.0f, p.stainAmount - dt / p.stainFadeTime);
        });
}
