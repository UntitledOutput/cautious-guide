#include "animation/animation_system.hpp"

#include "animation/animator.hpp"
#include "animation/pose.hpp"
#include "graphics/model_renderer.hpp"
#include "math/math.hpp"
#include "scene/transform.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
    math::vec4 sample(const graphics::AnimationData::Channel& c, float t)
    {
        using graphics::AnimInterp;
        const auto& times = c.times;
        const bool cubic = c.interp == AnimInterp::CubicSpline;
        auto value = [&](size_t k) { return c.values[cubic ? k * 3 + 1 : k]; };

        if (t <= times.front())
            return value(0);
        if (t >= times.back())
            return value(times.size() - 1);

        const size_t i = size_t(std::upper_bound(times.begin(), times.end(), t) - times.begin()) - 1;
        if (c.interp == AnimInterp::Step)
            return value(i);

        const float dt = times[i + 1] - times[i];
        const float u = (t - times[i]) / dt;

        if (cubic)
        {
            const math::vec4 p0 = value(i), p1 = value(i + 1);
            const math::vec4 m0 = c.values[i * 3 + 2] * dt;
            const math::vec4 m1 = c.values[(i + 1) * 3] * dt;
            const float u2 = u * u, u3 = u2 * u;
            return p0 * (2 * u3 - 3 * u2 + 1) + m0 * (u3 - 2 * u2 + u) + p1 * (-2 * u3 + 3 * u2) + m1 * (u3 - u2);
        }

        const math::vec4 a = value(i), b = value(i + 1);
        if (c.path == graphics::AnimPath::Rotation)
        {
            const math::quat q = math::slerp({a.x, a.y, a.z, a.w}, {b.x, b.y, b.z, b.w}, u);
            return {q.x, q.y, q.z, q.w};
        }
        return a + (b - a) * u;
    }

    float advance(float t, float dt, const graphics::AnimationData& clip)
    {
        if (clip.duration <= 0.0f)
            return 0.0f;
        t += dt;
        if (clip.loop)
        {
            t = std::fmod(t, clip.duration);
            if (t < 0.0f)
                t += clip.duration;
        }
        else
            t = std::clamp(t, 0.0f, clip.duration);
        return t;
    }

    void apply_clip(const graphics::AnimationData& clip, float time, const LayerMask& mask, float weight,
                    std::vector<NodeTRS>& local)
    {
        const bool additive = mask.type == LayerMask::Additive;
        for (const auto& c : clip.channels)
        {
            if (c.times.empty() || c.node >= local.size())
                continue;
            if (!mask.includedBones.empty() && !mask.includedBones.contains(c.node))
                continue;

            const math::vec4 v = sample(c, time);
            auto& n = local[c.node];

            if (additive)
            {
                const math::vec4 ref = sample(c, c.times.front());
                switch (c.path)
                {
                    case graphics::AnimPath::Translation:
                        n.t = n.t + math::vec3{v.x - ref.x, v.y - ref.y, v.z - ref.z} * weight;
                        break;
                    case graphics::AnimPath::Scale:
                        n.s = {n.s.x * std::lerp(1.0f, v.x / ref.x, weight),
                               n.s.y * std::lerp(1.0f, v.y / ref.y, weight),
                               n.s.z * std::lerp(1.0f, v.z / ref.z, weight)};
                        break;
                    case graphics::AnimPath::Rotation:
                    {
                        const math::quat delta =
                            math::conjugate(math::quat{ref.x, ref.y, ref.z, ref.w}) * math::quat{v.x, v.y, v.z, v.w};
                        n.r = math::normalize(n.r * math::slerp(math::quat::identity(), delta, weight));
                        break;
                    }
                }
                continue;
            }

            switch (c.path)
            {
                case graphics::AnimPath::Translation:
                    n.t = math::lerp(n.t, {v.x, v.y, v.z}, weight);
                    break;
                case graphics::AnimPath::Scale:
                    n.s = math::lerp(n.s, {v.x, v.y, v.z}, weight);
                    break;
                case graphics::AnimPath::Rotation:
                    n.r = math::normalize(math::slerp(n.r, math::normalize(math::quat{v.x, v.y, v.z, v.w}), weight));
                    break;
            }
        }
    }

    void blend_layer(std::vector<NodeTRS>& base, const std::vector<NodeTRS>& layer, const LayerMask& mask, float weight)
    {
        for (size_t i = 0; i < base.size(); ++i)
        {
            if (!mask.includedBones.empty() && !mask.includedBones.contains(u32(i)))
                continue;
            base[i].t = math::lerp(base[i].t, layer[i].t, weight);
            base[i].s = math::lerp(base[i].s, layer[i].s, weight);
            base[i].r = math::normalize(math::slerp(base[i].r, layer[i].r, weight));
        }
    }
}

namespace animation
{
    void run_animators(ecs::World& world, const graphics::ModelCache& models, float dt)
    {
        std::vector<NodeTRS> scratch;
        world.view<Animator, Pose, ModelRenderer>().each(
            [&](ecs::Entity, Animator& a, Pose& pose, ModelRenderer& renderer)
            {
                if (renderer.model == graphics::invalid_model)
                    return;

                const auto& asset = models.get(renderer.model);
                pose.local.resize(asset.nodes.size());
                for (size_t i = 0; i < asset.nodes.size(); ++i)
                    pose.local[i] = {asset.nodes[i].translation, asset.nodes[i].rotation, asset.nodes[i].scale};

                const float step = a.playing ? dt : 0.0f;

                for (auto& layer : a.layers)
                {
                    auto& h = layer.handler;

                    if (layer.weightFadeTime > 0.0f)
                    {
                        const float rate = step / layer.weightFadeTime;
                        layer.weight += std::clamp(layer.targetWeight - layer.weight, -rate, rate);
                    }
                    else
                        layer.weight = layer.targetWeight;

                    if (!layer.enabled || !h.currentAnimation.valid())
                    {
                        layer.queuedTriggers.clear();
                        continue;
                    }

                    if (!h.transitioning())
                    {
                        const auto& clip = h.currentAnimation.get(models);
                        const bool finished =
                            clip.duration > 0.0f && h.animationTime + step * h.animationSpeed >= clip.duration;

                        auto from_here = [&](const AnimationTransition& t) {
                            return t.sourceName == clip.name || (t.sourceName == "*" && t.destinationName != clip.name);
                        };

                        int chosen = -1;
                        for (auto trig = layer.queuedTriggers.rbegin();
                             trig != layer.queuedTriggers.rend() && chosen < 0; ++trig)
                            for (size_t ti = 0; ti < layer.transitions.size(); ++ti)
                                if (layer.transitions[ti].trigger == *trig && from_here(layer.transitions[ti]))
                                {
                                    chosen = int(ti);
                                    break;
                                }

                        if (chosen < 0 && finished)
                            for (size_t ti = 0; ti < layer.transitions.size(); ++ti)
                            {
                                const auto& t = layer.transitions[ti];
                                if (t.trigger.empty() && t.sourceName == clip.name)
                                {
                                    chosen = int(ti);
                                    break;
                                }
                            }

                        if (chosen >= 0)
                        {
                            const auto& t = layer.transitions[size_t(chosen)];
                            const AnimationRef dest =
                                AnimationRef::from_name(h.currentAnimation.model, t.destinationName, models);
                            if (dest.valid())
                            {
                                h.queue_transition(chosen, dest);
                                const float nextDuration = dest.get(models).duration;
                                if (t.syncTime && clip.duration > 0.0f && nextDuration > 0.0f)
                                    h.nextAnimationTime =
                                        std::fmod(h.animationTime / clip.duration, 1.0f) * nextDuration;
                            }
                        }

                        layer.queuedTriggers.clear();
                    }

                    h.animationTime = advance(h.animationTime, step * h.animationSpeed, h.currentAnimation.get(models));

                    float fade = 0.0f;
                    if (h.transitioning())
                    {
                        const auto& t = layer.transitions[size_t(h.currentTransition)];
                        h.nextAnimationTime =
                            advance(h.nextAnimationTime, step * t.destinationSpeed, h.nextAnimation.get(models));
                        h.transitionTime += step;

                        if (t.type == Instant || h.transitionTime >= t.duration)
                            h.complete_transition(t);
                        else
                            fade = t.duration > 0.0f ? std::clamp(h.transitionTime / t.duration, 0.0f, 1.0f) : 1.0f;
                    }

                    if (layer.weight <= 0.0f)
                        continue;

                    const bool additive = layer.layerMask.type == LayerMask::Additive;
                    scratch = pose.local;
                    apply_clip(h.currentAnimation.get(models), h.animationTime, layer.layerMask,
                               additive ? 1.0f - fade : 1.0f, scratch);
                    if (h.transitioning())
                        apply_clip(h.nextAnimation.get(models), h.nextAnimationTime, layer.layerMask, fade, scratch);

                    blend_layer(pose.local, scratch, layer.layerMask, layer.weight);
                }

                pose.nodeWorld.resize(pose.local.size());
                for (size_t i = 0; i < pose.local.size(); ++i)
                {
                    const auto& n = pose.local[i];
                    const math::mat4 local = math::translate(n.t) * math::to_mat4(n.r) * math::scale(n.s);
                    const int parent = asset.nodes[i].parent;
                    pose.nodeWorld[i] = parent < 0 ? local : pose.nodeWorld[size_t(parent)] * local;
                }
            });
    }

    void bind_pose_follower(ecs::World& w, const graphics::ModelCache& models, ecs::Entity follower, ecs::Entity source,
                            const std::vector<std::pair<std::string, std::string>>& remap, bool mirrorX)
    {
        const auto& mine = models.get(w.get<ModelRenderer>(follower).model);
        const auto& theirs = models.get(w.get<ModelRenderer>(source).model);

        std::unordered_map<std::string_view, u32> lookup;
        for (u32 i = 0; i < theirs.nodes.size(); ++i)
            lookup.emplace(theirs.nodes[i].name, i);

        const math::mat4 flip = math::scale(math::vec3{-1.0f, 1.0f, 1.0f});

        PoseFollower f{source};
        f.sourceNode.resize(mine.nodes.size(), UINT32_MAX);
        f.offset.resize(mine.nodes.size(), math::mat4::identity());
        for (u32 i = 0; i < mine.nodes.size(); ++i)
        {
            const std::string_view original = mine.nodes[i].name;
            std::string_view name = original;
            for (const auto& [from, to] : remap)
                if (from == name)
                    name = to;

            auto it = lookup.find(name);
            if (it == lookup.end())
                continue;
            f.sourceNode[i] = it->second;

            if (auto o = lookup.find(original); mirrorX && o != lookup.end())
                f.offset[i] =
                    math::inverse_affine(theirs.restWorld[it->second]) * flip * theirs.restWorld[o->second] * flip;
        }

        w.add<PoseFollower>(follower, std::move(f));
        if (!w.contains<Pose>(follower))
            w.add<Pose>(follower);
    }

    void follow_poses(ecs::World& w, const graphics::ModelCache& models)
    {
        w.view<PoseFollower, Pose, ModelRenderer>().each(
            [&](ecs::Entity, PoseFollower& f, Pose& pose, ModelRenderer& mr)
            {
                const Pose* src = w.try_get<Pose>(f.source);
                if (!src || src->nodeWorld.empty() || mr.model == graphics::invalid_model)
                    return;

                const auto& nodes = models.get(mr.model).nodes;
                pose.nodeWorld.resize(nodes.size());
                for (size_t i = 0; i < nodes.size(); ++i)
                {
                    const u32 s = f.sourceNode[i];
                    if (s < src->nodeWorld.size())
                    {
                        pose.nodeWorld[i] = src->nodeWorld[s] * f.offset[i];
                        continue;
                    }
                    const auto& n = nodes[i];
                    const math::mat4 local =
                        math::translate(n.translation) * math::to_mat4(n.rotation) * math::scale(n.scale);
                    pose.nodeWorld[i] = n.parent < 0 ? local : pose.nodeWorld[size_t(n.parent)] * local;
                }
            });
    }
}
