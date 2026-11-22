#include "animation/animation_system.hpp"

#include "animation/animator.hpp"
#include "animation/pose.hpp"
#include "graphics/model_renderer.hpp"
#include "math/math.hpp"
#include "scene/hierarchy.hpp"
#include "scene/transform.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>


namespace
{
    float sample_baked(const std::vector<float>& s, float frame)
    {
        if (s.empty())
            return 0.0f;
        if (s.size() == 1)
            return s[0];
        const float f = std::clamp(frame, 0.0f, float(s.size() - 1));
        const size_t i = size_t(f);
        const size_t j = std::min(i + 1, s.size() - 1);
        return s[i] + (s[j] - s[i]) * (f - float(i));
    }

    float wrap_frame(float frame, u32 frameCount, bool loop)
    {
        if (frameCount == 0)
            return 0.0f;
        if (!loop)
            return std::clamp(frame, 0.0f, float(frameCount));
        frame = std::fmod(frame, float(frameCount));
        return frame < 0.0f ? frame + float(frameCount) : frame;
    }

    template <typename T>
    int find_named(const std::vector<T>& v, std::string_view name)
    {
        for (size_t i = 0; i < v.size(); ++i)
            if (v[i].name == name)
                return int(i);
        return -1;
    }

    void set_component(graphics::ParamValue& value, u32 c, float x)
    {
        std::visit(
            [&](auto& v)
            {
                using T = std::decay_t<decltype(v)>;
                if constexpr (std::is_same_v<T, float>)
                {
                    if (c == 0)
                        v = x;
                }
                else if constexpr (std::is_same_v<T, int>)
                {
                    if (c == 0)
                        v = int(std::lround(x));
                }
                else
                {
                    constexpr u32 n = u32(sizeof(T) / sizeof(float));
                    if (c < n)
                        reinterpret_cast<float*>(&v)[c] = x;
                }
            },
            value);
    }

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
        if (!additive && weight >= 0.5f)
            for (const auto& [node, compensate] : clip.segmentScale)
                if (node < local.size() && (mask.includedBones.empty() || mask.includedBones.contains(node)))
                    local[node].compensate = compensate;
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
            if (weight >= 0.5f)
                base[i].compensate = layer[i].compensate;
        }
    }

    void step_blend(AnimationLayer& layer, const std::vector<NodeTRS>& shown, float step)
    {
        PoseBlend& b = layer.blend;
        if (b.pending)
        {
            b.pending = false;
            b.from = shown;
        }
        if (b.from.empty())
            return;
        b.time += step;
        if (b.time >= b.seconds)
            b.from.clear();
    }

    void blend_from(const AnimationLayer& layer, const std::vector<NodeTRS>& to, std::vector<NodeTRS>& out)
    {
        const PoseBlend& b = layer.blend;
        if (b.from.size() != to.size())
            return;
        std::vector<NodeTRS> pose = to;
        const float progress = b.progress();
        for (size_t i = 0; i < pose.size(); ++i)
        {
            pose[i].t = math::lerp(b.from[i].t, to[i].t, progress);
            pose[i].s = math::lerp(b.from[i].s, to[i].s, progress);
            pose[i].r = math::normalize(math::slerp(b.from[i].r, to[i].r, progress));
            if (progress < 0.5f)
                pose[i].compensate = b.from[i].compensate;
        }
        blend_layer(out, pose, layer.layerMask, 1.0f);
    }
}


namespace animation
{
    void chain_node(Pose& pose, const graphics::ModelAsset& asset, u32 node)
    {
        const auto& n = pose.local[node];
        const int parent = asset.nodes[node].parent;
        math::mat4 local = math::translate(n.t) * math::to_mat4(n.r) * math::scale(n.s);
        if (parent >= 0 && n.compensate)
        {
            const math::vec3 ps = pose.local[size_t(parent)].s;
            const math::vec3 undo{ps.x != 0.0f ? 1.0f / ps.x : 1.0f, ps.y != 0.0f ? 1.0f / ps.y : 1.0f,
                                  ps.z != 0.0f ? 1.0f / ps.z : 1.0f};
            local = math::translate(n.t) * math::scale(undo) * math::to_mat4(n.r) * math::scale(n.s);
        }
        pose.nodeWorld[node] = parent < 0 ? local : pose.nodeWorld[size_t(parent)] * local;
    }

    void chain_pose(Pose& pose, const graphics::ModelAsset& asset)
    {
        pose.nodeWorld.resize(pose.local.size());
        for (size_t i = 0; i < pose.local.size(); ++i)
            chain_node(pose, asset, u32(i));
    }

    void run_layers(Animator& animator, Pose& pose, const graphics::ModelAsset& asset, const ModelClips& clips,
                    bool evaluate, float step)
    {
        std::vector<NodeTRS> scratch, mixed;
        const auto clip_of = [&](const AnimationRef& ref) -> const graphics::AnimationData&
        { return clips(ref.model)[ref.index]; };
        const auto find_clip = [&](graphics::ModelHandle model, std::string_view name)
        {
            const int i = find_named(clips(model), name);
            return i >= 0 ? AnimationRef{model, u32(i)} : AnimationHandler::invalid_ref;
        };

        pose.local.resize(asset.nodes.size());
        for (size_t i = 0; evaluate && i < asset.nodes.size(); ++i)
            pose.local[i] = {asset.nodes[i].translation, asset.nodes[i].rotation, asset.nodes[i].scale,
                             asset.nodes[i].segmentScaleCompensate};

        for (auto& layer : animator.layers)
        {
            auto& h = layer.handler;

            if (layer.weightFadeTime > 0.0f)
            {
                const float rate = step / layer.weightFadeTime;
                layer.weight += std::clamp(layer.targetWeight - layer.weight, -rate, rate);
            }
            else
                layer.weight = layer.targetWeight;

            step_blend(layer, animator.shown, step);

            if (layer.stopped && layer.enabled)
            {
                layer.queuedTriggers.clear();
                if (evaluate && layer.blend.active())
                    blend_from(layer, pose.local, pose.local);
                continue;
            }

            if (!layer.enabled || !h.currentAnimation.valid())
            {
                layer.queuedTriggers.clear();
                continue;
            }

            if (!h.transitioning())
            {
                const auto& clip = clip_of(h.currentAnimation);
                const bool finished =
                    clip.duration > 0.0f && h.animationTime + step * h.animationSpeed >= clip.duration;

                auto from_here = [&](const AnimationTransition& t)
                {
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
                    const AnimationRef dest = find_clip(h.currentAnimation.model, t.destinationName);
                    if (dest.valid())
                    {
                        h.queue_transition(chosen, dest);
                        const float nextDuration = clip_of(dest).duration;
                        if (t.syncTime && clip.duration > 0.0f && nextDuration > 0.0f)
                            h.nextAnimationTime = std::fmod(h.animationTime / clip.duration, 1.0f) * nextDuration;
                    }
                }

                layer.queuedTriggers.clear();
            }

            h.animationTime = advance(h.animationTime, step * h.animationSpeed, clip_of(h.currentAnimation));

            float fade = 0.0f;
            if (h.transitioning())
            {
                const auto& t = layer.transitions[size_t(h.currentTransition)];
                h.nextAnimationTime = advance(h.nextAnimationTime, step * t.destinationSpeed, clip_of(h.nextAnimation));
                h.transitionTime += step;

                if (t.type == Instant || h.transitionTime >= t.duration)
                    h.complete_transition(t);
                else
                    fade = t.duration > 0.0f ? std::clamp(h.transitionTime / t.duration, 0.0f, 1.0f) : 1.0f;
            }

            if (!evaluate || layer.weight <= 0.0f)
                continue;

            const bool additive = layer.layerMask.type == LayerMask::Additive;
            scratch = pose.local;
            apply_clip(clip_of(h.currentAnimation), h.animationTime, layer.layerMask,
                       additive ? 1.0f - fade : 1.0f, scratch);
            if (h.transitioning())
                apply_clip(clip_of(h.nextAnimation), h.nextAnimationTime, layer.layerMask, fade, scratch);
            else if (layer.mixAnimation.valid() && layer.mixWeight > 0.0f)
            {
                const auto& clip = clip_of(h.currentAnimation);
                const auto& partner = clip_of(layer.mixAnimation);
                const float time = clip.duration > 0.0f ? h.animationTime / clip.duration * partner.duration : 0.0f;
                mixed = pose.local;
                apply_clip(partner, time, layer.layerMask, 1.0f, mixed);
                blend_layer(scratch, mixed, layer.layerMask, std::min(layer.mixWeight, 1.0f));
            }
            if (layer.blend.active())
                blend_from(layer, scratch, scratch);

            blend_layer(pose.local, scratch, layer.layerMask, layer.weight);
        }

        if (!evaluate)
            animator.shown.clear();
        else if (std::any_of(animator.layers.begin(), animator.layers.end(),
                             [](const AnimationLayer& layer) { return layer.blended; }))
            animator.shown = pose.local;
    }

    void run_animators(ecs::World& world, const graphics::ModelCache& models, float dt)
    {
        const ModelClips clips = [&](graphics::ModelHandle m) -> const std::vector<graphics::AnimationData>&
        { return models.get(m).animations; };
        std::vector<ecs::Entity> sources;
        world.view<PoseFollower, ModelRenderer>().each(
            [&](ecs::Entity, PoseFollower& f, ModelRenderer& mr)
            {
                if (mr.visible)
                    sources.push_back(f.source);
            });
        const auto pose_needed = [&](ecs::Entity e, const ModelRenderer& mr, const Pose& pose)
        {
            if (mr.visible || pose.nodeWorld.empty() || std::find(sources.begin(), sources.end(), e) != sources.end())
                return true;
            const auto* h = world.try_get<scene::Hierarchy>(e);
            for (ecs::Entity c = h ? h->firstChild : ecs::null_entity; c != ecs::null_entity;)
            {
                const auto& child = world.get<scene::Hierarchy>(c);
                const auto* renderer = world.try_get<ModelRenderer>(c);
                if (child.parentNode != UINT32_MAX && (!renderer || renderer->visible))
                    return true;
                c = child.nextSibling;
            }
            return false;
        };
        world.view<Animator, Pose, ModelRenderer>().each(
            [&](ecs::Entity e, Animator& a, Pose& pose, ModelRenderer& renderer)
            {
                if (renderer.model == graphics::invalid_model)
                    return;

                const auto& asset = models.get(renderer.model);
                const bool evaluate = pose_needed(e, renderer, pose) || pose.nodeWorld.size() != asset.nodes.size();
                const float step = a.playing ? dt : 0.0f;

                run_layers(a, pose, asset, clips, evaluate, step);

                if (!evaluate)
                    return;
                const auto* editor = world.try_get<PoseEditor>(e);
                if (editor && editor->beforeChain)
                    editor->beforeChain(e, pose, asset, step);
                chain_pose(pose, asset);
                if (editor && editor->afterChain)
                    editor->afterChain(e, pose, asset, step);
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


    ActiveAnims followed_anims(MaterialAnimator& material, const Animator* animator, const graphics::ModelAsset& asset,
                               const ModelClips& clips)
    {
        ActiveAnims active;
        material.ownPatterns = false;
        const auto layer_at = [&](int i) -> const AnimationLayer*
        { return animator && i >= 0 && size_t(i) < animator->layers.size() ? &animator->layers[size_t(i)] : nullptr; };
        const AnimationLayer* layer = layer_at(material.upperLayer);
        if (!layer || !layer->playing())
            layer = layer_at(material.followLayer);
        if (!layer || !layer->handler.currentAnimation.valid())
            return active;

        const AnimationHandler& h = layer->handler;
        const auto& clip = clips(h.currentAnimation.model)[h.currentAnimation.index];
        const float frame = h.animationTime * 60.0f;
        const int own = find_named(asset.materialAnims, clip.name);
        const int fallback = material.fallbackClip.empty() ? -1 : find_named(asset.materialAnims, material.fallbackClip);
        const bool params = own >= 0 && !asset.materialAnims[size_t(own)].params.empty();
        material.ownPatterns = own >= 0 && !asset.materialAnims[size_t(own)].patterns.empty();
        if (fallback >= 0 && fallback != own && !(params && material.ownPatterns))
            active.material.push_back({fallback, 0.0f, !params, !material.ownPatterns});
        if (own >= 0)
        {
            const auto& a = asset.materialAnims[size_t(own)];
            active.material.push_back({own, wrap_frame(frame, a.frameCount, a.loop || clip.loop)});
        }

        const int shown = find_named(asset.visibilityAnims, clip.name);
        if (shown >= 0)
        {
            const auto& a = asset.visibilityAnims[size_t(shown)];
            active.visibility.push_back({shown, wrap_frame(frame, a.frameCount, a.loop || clip.loop)});
        }
        else if (const int i = find_named(asset.visibilityAnims, material.fallbackClip); i >= 0)
            active.visibility.push_back({i, 0.0f});
        return active;
    }

    void run_material_anims(ecs::World& world, const graphics::ModelCache& models, graphics::RenderMgr& r, float dt)
    {
        const ModelClips clips = [&](graphics::ModelHandle m) -> const std::vector<graphics::AnimationData>&
        { return models.get(m).animations; };
        world.view<MaterialAnimator, ModelRenderer>().each(
            [&](ecs::Entity e, MaterialAnimator& ma, ModelRenderer& mr)
            {
                if (mr.model == graphics::invalid_model)
                    return;
                const auto& asset = models.get(mr.model);

                const auto* animator = world.try_get<Animator>(e);
                ActiveAnims active = followed_anims(ma, animator, asset, clips);
                const auto add = [&](std::string_view clip, float seconds, bool loop)
                {
                    if (const int i = find_named(asset.materialAnims, clip); i >= 0)
                    {
                        const auto& a = asset.materialAnims[size_t(i)];
                        active.material.push_back({i, wrap_frame(seconds * 60.0f, a.frameCount, a.loop || loop)});
                    }
                    if (const int i = find_named(asset.visibilityAnims, clip); i >= 0)
                    {
                        const auto& a = asset.visibilityAnims[size_t(i)];
                        active.visibility.push_back({i, wrap_frame(seconds * 60.0f, a.frameCount, a.loop || loop)});
                    }
                };

                for (auto& t : ma.tracks)
                {
                    t.time += dt * t.speed;
                    add(t.clip, t.time, t.loop);
                }
                std::erase_if(ma.tracks,
                              [&](const MaterialAnimTrack& t)
                              {
                                  if (t.loop || t.hold)
                                      return false;
                                  const int m = find_named(asset.materialAnims, t.clip);
                                  const int v = find_named(asset.visibilityAnims, t.clip);
                                  const u32 frames =
                                      std::max(m >= 0 ? asset.materialAnims[size_t(m)].frameCount : 0u,
                                               v >= 0 ? asset.visibilityAnims[size_t(v)].frameCount : 0u);
                                  return t.time * 60.0f >= float(frames);
                              });

                const auto handle_for = [&](u32 slot)
                { return slot < mr.overrides.size() ? mr.overrides[slot] : graphics::invalid_material; };

                const auto set_texture = [&](const graphics::MaterialAnimData& a,
                                             const graphics::MaterialAnimData::TextureTrack& t, u16 index)
                {
                    const auto h = handle_for(t.material);
                    if (h == graphics::invalid_material || index >= a.textures.size())
                        return;
                    const auto it = asset.textureByName.find(a.textures[index]);
                    if (it == asset.textureByName.end())
                        return;
                    for (const auto& s : t.samplers)
                        r.set_material_texture(h, s, it->second);
                };

                std::vector<int> now;
                for (const MaterialAnimUse& use : active.material)
                {
                    if (use.params)
                        now.push_back(use.index * 2);
                    if (use.patterns)
                        now.push_back(use.index * 2 + 1);
                }
                for (int prev : ma.applied)
                {
                    if (std::find(now.begin(), now.end(), prev) != now.end())
                        continue;
                    const auto& a = asset.materialAnims[size_t(prev / 2)];
                    if (prev % 2 == 1)
                    {
                        for (const auto& t : a.patterns)
                            set_texture(a, t, t.base);
                        continue;
                    }
                    for (const auto& p : a.params)
                    {
                        const auto h = handle_for(p.material);
                        if (h == graphics::invalid_material)
                            continue;
                        const auto& base = asset.materialData[p.material].params;
                        if (const auto it = base.find(p.param); it != base.end())
                            std::visit([&](const auto& v) { r.set_material_param(h, p.param, v); }, it->second);
                    }
                }
                ma.applied = now;

                std::map<std::pair<u32, std::string>, graphics::ParamValue> values;
                for (const auto& [i, frame, params, patterns] : active.material)
                {
                    const auto& a = asset.materialAnims[size_t(i)];
                    for (const auto& p : a.params)
                    {
                        if (!params)
                            break;
                        if (handle_for(p.material) == graphics::invalid_material)
                            continue;
                        const auto key = std::make_pair(p.material, p.param);
                        auto it = values.find(key);
                        if (it == values.end())
                        {
                            const auto& base = asset.materialData[p.material].params;
                            const auto b = base.find(p.param);
                            if (b == base.end())
                                continue;
                            it = values.emplace(key, b->second).first;
                        }
                        set_component(it->second, p.component, sample_baked(p.samples, frame));
                    }
                    for (const auto& t : a.patterns)
                        if (patterns && !t.samples.empty())
                            set_texture(a, t, t.samples[std::min(size_t(frame), t.samples.size() - 1)]);
                }
                for (const auto& [key, value] : values)
                    std::visit([&](const auto& v) { r.set_material_param(handle_for(key.first), key.second, v); },
                               value);

                if (auto* pose = world.try_get<Pose>(e))
                {
                    pose->nodeVisible.assign(asset.nodes.size(), 1);
                    for (const auto& [i, frame] : active.visibility)
                    {
                        const auto& a = asset.visibilityAnims[size_t(i)];
                        for (size_t n = 0; n < a.nodes.size(); ++n)
                        {
                            const auto& s = a.samples[n];
                            if (!s.empty() && a.nodes[n] < pose->nodeVisible.size())
                                pose->nodeVisible[a.nodes[n]] = s[std::min(size_t(frame), s.size() - 1)];
                        }
                    }
                }
            });
    }
}