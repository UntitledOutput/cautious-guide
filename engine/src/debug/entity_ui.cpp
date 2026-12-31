#include "debug/entity_ui.hpp"

#include "animation/animator.hpp"
#include "animation/pose.hpp"
#include "core/engine.hpp"
#include "fx/paint.hpp"
#include "fx/particle.hpp"
#include "graphics/camera.hpp"
#include "graphics/model.hpp"
#include "graphics/model_renderer.hpp"
#include "physics/world.hpp"
#include "scene/transform.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstdio>

namespace
{
    struct ComponentUi
    {
        std::string title;
        debug::ComponentFinder find;
        debug::ComponentDrawer draw;
    };

    std::vector<ComponentUi> componentUis;
    std::vector<std::string> layerNames;

    std::string layer_name(int bit)
    {
        if (size_t(bit) < layerNames.size() && !layerNames[size_t(bit)].empty())
            return layerNames[size_t(bit)];
        return "Layer " + std::to_string(bit);
    }

    std::string layer_summary(u32 layers)
    {
        if (layers == 0)
            return "Nothing";
        if (layers == ~0u)
            return "Everything";

        std::string text;
        for (int bit = 0; bit < 32; ++bit)
            if (layers & (1u << bit))
                text += (text.empty() ? "" : ", ") + layer_name(bit);
        return text;
    }

    void draw_transform(Engine&, scene::Transform& t)
    {
        ImGui::DragFloat3("Position", &t.position.x, 0.05f);
        if (ImGui::DragFloat4("Rotation", &t.rotation.x, 0.005f, -1.0f, 1.0f))
            t.rotation = math::normalize(t.rotation);
        ImGui::DragFloat3("Scale", &t.scale.x, 0.01f);
    }

    void draw_model(Engine& engine, ModelRenderer& renderer)
    {
        if (engine.models().alive(renderer.model))
        {
            const auto& asset = engine.models().get(renderer.model);
            ImGui::TextWrapped("%s", asset.name.c_str());
            ImGui::TextDisabled("%zu parts, %zu bones", asset.parts.size(), asset.nodes.size());
        }
        ImGui::Checkbox("Visible", &renderer.visible);
        ImGui::Checkbox("Casts shadow", &renderer.castShadow);
    }

    void change_shape(physics::Collider& c, physics::ShapeType shape)
    {
        // keep about the same size
        math::vec3 half{};
        switch (c.shape)
        {
            case physics::ShapeType::Sphere:
                half = {c.sphere.radius, c.sphere.radius, c.sphere.radius};
                break;
            case physics::ShapeType::Capsule:
                half = {c.capsule.radius, c.capsule.radius + c.capsule.halfHeight, c.capsule.radius};
                break;
            default:
                half = c.box.halfExtents;
                break;
        }

        c.shape = shape;
        if (shape == physics::ShapeType::Sphere)
            c.sphere = {std::max({half.x, half.y, half.z})};
        else if (shape == physics::ShapeType::Capsule)
        {
            const float radius = std::max(half.x, half.z);
            c.capsule = {radius, std::max(half.y - radius, 0.0f)};
        }
        else
            c.box = {half};
    }

    void draw_collider(Engine& engine, physics::Collider& c)
    {
        constexpr float most = 100000.0f;
        if (c.shape == physics::ShapeType::Mesh)
        {
            if (const auto* mesh = engine.physics().mesh(c.mesh.id))
            {
                const math::vec3 size = mesh->bounds_max() - mesh->bounds_min();
                ImGui::Text("Mesh, %u triangles", mesh->triangle_count());
                ImGui::Text("Size %.1f %.1f %.1f", size.x, size.y, size.z);
            }
            else
                ImGui::TextDisabled("Mesh is gone");
        }
        else
        {
            int shape = int(c.shape);
            if (ImGui::Combo("Shape", &shape, "Sphere\0Capsule\0Box\0"))
                change_shape(c, physics::ShapeType(shape));

            if (c.shape == physics::ShapeType::Sphere)
                ImGui::DragFloat("Radius", &c.sphere.radius, 0.05f, 0.0f, most);
            else if (c.shape == physics::ShapeType::Capsule)
            {
                ImGui::DragFloat("Radius", &c.capsule.radius, 0.05f, 0.0f, most);
                ImGui::DragFloat("Half height", &c.capsule.halfHeight, 0.05f, 0.0f, most);
            }
            else
                ImGui::DragFloat3("Half size", &c.box.halfExtents.x, 0.05f, 0.0f, most);
        }

        ImGui::DragFloat3("Offset", &c.offset.x, 0.05f);
        debug::layer_field("Layer", c.layer);
        debug::layer_field("Hits", c.mask);
        ImGui::Checkbox("Trigger", &c.isTrigger);
    }

    void draw_body(Engine&, physics::RigidBody& body)
    {
        int type = int(body.type);
        if (ImGui::Combo("Type", &type, "Static\0Kinematic\0Dynamic\0"))
            body.type = physics::RigidBody::Type(type);
        ImGui::DragFloat3("Velocity", &body.velocity.x, 0.1f);
        ImGui::DragFloat("Inverse mass", &body.invMass, 0.01f, 0.0f, 1000.0f);
        ImGui::DragFloat("Gravity", &body.gravityScale, 0.01f);
        ImGui::SliderFloat("Bounce", &body.restitution, 0.0f, 1.0f);
        ImGui::SliderFloat("Friction", &body.friction, 0.0f, 1.0f);
    }

    void draw_controller(Engine& engine, physics::CharacterController& c)
    {
        ImGui::SliderFloat("Max slope", &c.maxSlopeDeg, 0.0f, 90.0f, "%.1f deg");
        ImGui::DragFloat("Step height", &c.stepHeight, 0.01f, 0.0f, 100.0f);
        ImGui::DragFloat("Step speed", &c.stepSpeed, 0.01f, 0.0f, 100.0f);
        ImGui::DragFloat("Snap", &c.snapDistance, 0.01f, 0.0f, 100.0f);
        ImGui::DragFloat("Look ahead", &c.lookAhead, 0.01f, 0.0f, 100.0f);
        ImGui::DragFloat("Skin", &c.skin, 0.001f, 0.0f, 10.0f, "%.3f");
        debug::layer_field("Hits", c.mask);

        ImGui::TextDisabled("%s%s%s", c.grounded ? "On the ground" : "In the air", c.hitWall ? ", at a wall" : "",
                            c.hitCeiling ? ", at a ceiling" : "");
        if (c.grounded)
        {
            ImGui::TextDisabled("Ground normal %.2f %.2f %.2f", c.groundNormal.x, c.groundNormal.y, c.groundNormal.z);
            debug::entity_field(engine, "Ground", c.ground);
        }
    }

    void draw_camera(Engine&, graphics::Camera& c)
    {
        ImGui::SliderFloat("View angle", &c.fov, 1.0f, 170.0f, "%.1f deg");
        ImGui::DragFloat("Near", &c.z_near, 0.01f, 0.001f, 1000.0f, "%.3f");
        ImGui::DragFloat("Far", &c.z_far, 100.0f, 1.0f, 10000000.0f, "%.0f");
        c.z_near = std::max(c.z_near, 0.001f);
        c.z_far = std::max(c.z_far, c.z_near + 0.1f);
    }

    std::string clip_name(Engine& engine, const AnimationRef& clip)
    {
        if (!clip.valid() || !engine.models().alive(clip.model))
            return "None";
        const auto& clips = engine.models().get(clip.model).animations;
        return clip.index < clips.size() ? clips[clip.index].name : "None";
    }

    void draw_animator(Engine& engine, Animator& animator)
    {
        ImGui::Checkbox("Playing", &animator.playing);
        for (size_t i = 0; i < animator.layers.size(); ++i)
        {
            AnimationLayer& layer = animator.layers[i];
            const std::string name = clip_name(engine, layer.handler.currentAnimation);

            ImGui::PushID(int(i));
            if (ImGui::TreeNodeEx("##layer", ImGuiTreeNodeFlags_SpanAvailWidth, "Layer %zu: %s", i, name.c_str()))
            {
                ImGui::Checkbox("Enabled", &layer.enabled);
                ImGui::DragFloat("Time", &layer.handler.animationTime, 0.01f, 0.0f, 10000.0f, "%.2f s");
                ImGui::DragFloat("Speed", &layer.handler.animationSpeed, 0.01f, -10.0f, 10.0f);
                ImGui::SliderFloat("Weight", &layer.targetWeight, 0.0f, 1.0f);
                if (layer.mixAnimation.valid())
                    ImGui::TextDisabled("mixed with %s, %.2f", clip_name(engine, layer.mixAnimation).c_str(),
                                        layer.mixWeight);
                if (layer.stopped)
                    ImGui::TextDisabled("stopped");
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
    }

    void draw_material_animator(Engine&, MaterialAnimator& animator)
    {
        if (animator.tracks.empty())
            ImGui::TextDisabled("Nothing playing");
        for (size_t i = 0; i < animator.tracks.size(); ++i)
        {
            MaterialAnimTrack& track = animator.tracks[i];
            ImGui::PushID(int(i));
            ImGui::TextUnformatted(track.clip.c_str());
            ImGui::DragFloat("Time", &track.time, 0.01f, 0.0f, 10000.0f, "%.2f s");
            ImGui::DragFloat("Speed", &track.speed, 0.01f, -10.0f, 10.0f);
            ImGui::Checkbox("Loop", &track.loop);
            ImGui::SameLine();
            ImGui::Checkbox("Hold", &track.hold);
            ImGui::PopID();
        }
    }

    void draw_pose(Engine& engine, PoseFollower& follower)
    {
        debug::entity_field(engine, "Follows", follower.source);
        ImGui::TextDisabled("%zu bones", follower.sourceNode.size());
    }

    void draw_emitter(Engine&, fx::ParticleEmitter& e)
    {
        ImGui::TextDisabled("%u of %u alive, %s", e.live, e.capacity, e.cpuSim ? "on the CPU" : "on the GPU");
        ImGui::DragFloat("Size", &e.size, 0.01f, 0.0f, 1000.0f);
        ImGui::DragFloat("Size jitter", &e.sizeJitter, 0.01f, 0.0f, 1.0f);
        ImGui::DragFloat("Lifetime", &e.lifetime, 0.01f, 0.0f, 1000.0f, "%.2f s");
        ImGui::DragFloat("Life jitter", &e.lifetimeJitter, 0.01f, 0.0f, 1.0f);
        ImGui::DragFloat3("Gravity", &e.gravity.x, 0.1f);
        ImGui::DragFloat("Delay", &e.gravityDelay, 0.01f, 0.0f, 100.0f, "%.2f s");
        ImGui::DragFloat("Drag", &e.drag, 0.01f, 0.0f, 100.0f);
        ImGui::DragFloat("Rotation", &e.rotation, 0.01f);
        ImGui::DragFloat("Spin", &e.spin, 0.01f);

        ImGui::Checkbox("Collides", &e.collide);
        if (!e.collide)
            return;

        ImGui::DragFloat("Radius", &e.collisionRadius, 0.01f, 0.0f, 100.0f);
        debug::layer_field("Hits", e.collisionMask);
        ImGui::DragFloat("Target radius", &e.targetRadius, 0.01f, 0.0f, 100.0f);
        debug::layer_field("Targets", e.targetMask);
        ImGui::DragFloat("Bounce", &e.bounce, 0.01f, 0.0f, 1.0f);
        int bounces = e.maxBounces;
        if (ImGui::SliderInt("Bounces", &bounces, 0, 100))
            e.maxBounces = u8(std::clamp(bounces, 0, 255));
    }

    void draw_paintable(Engine&, fx::PaintableObject& paint)
    {
        ImGui::Text("%d x %d texels", paint.size, paint.size);
        ImGui::TextDisabled("painted %u times, %zu waiting", paint.revision,
                            paint.pending.size() + paint.pendingLocal.size());
    }

    void draw_probe(Engine&, fx::PaintProbe& probe)
    {
        ImGui::DragFloat3("Offset", &probe.offset.x, 0.05f);
        ImGui::DragFloat3("Direction", &probe.direction.x, 0.01f);
        ImGui::DragFloat("Distance", &probe.distance, 0.05f, 0.0f, 1000.0f);
        ImGui::DragFloat("Radius", &probe.radius, 0.05f, 0.0f, 1000.0f);
        ImGui::DragFloat("Height", &probe.height, 0.05f, 0.0f, 1000.0f);
        debug::layer_field("Hits", probe.mask);
    }

    // the engines own types come first
    void add_engine_types()
    {
        static bool added = false;
        if (added)
            return;
        added = true;

        std::vector<ComponentUi> game = std::move(componentUis);
        componentUis.clear();
        debug::add_component_ui<scene::Transform>("Transform", draw_transform);
        debug::add_component_ui<ModelRenderer>("Model", draw_model);
        debug::add_component_ui<physics::Collider>("Collider", draw_collider);
        debug::add_component_ui<physics::RigidBody>("Rigid body", draw_body);
        debug::add_component_ui<physics::CharacterController>("Character controller", draw_controller);
        debug::add_component_ui<graphics::Camera>("Camera", draw_camera);
        debug::add_component_ui<Animator>("Animator", draw_animator);
        debug::add_component_ui<MaterialAnimator>("Material animation", draw_material_animator);
        debug::add_component_ui<PoseFollower>("Pose follower", draw_pose);
        debug::add_component_ui<fx::ParticleEmitter>("Particles", draw_emitter);
        debug::add_component_ui<fx::PaintableObject>("Paint surface", draw_paintable);
        debug::add_component_ui<fx::PaintProbe>("Paint probe", draw_probe);
        for (ComponentUi& ui : game)
            componentUis.push_back(std::move(ui));
    }
}

void debug::add_component_ui(std::string title, ComponentFinder find, ComponentDrawer draw)
{
    for (ComponentUi& ui : componentUis)
        if (ui.title == title)
        {
            ui.find = std::move(find);
            ui.draw = std::move(draw);
            return;
        }
    componentUis.push_back({std::move(title), std::move(find), std::move(draw)});
}

void debug::set_layer_names(std::vector<std::string> names) { layerNames = std::move(names); }

bool debug::layer_field(const char* label, u32& layers)
{
    const std::string summary = layer_summary(layers);
    if (!ImGui::BeginCombo(label, summary.c_str(), ImGuiComboFlags_HeightLarge))
    {
        ImGui::SetItemTooltip("%s", summary.c_str());
        return false;
    }

    const u32 before = layers;
    if (ImGui::Button("Everything"))
        layers = ~0u;
    ImGui::SameLine();
    if (ImGui::Button("Nothing"))
        layers = 0;

    const int shown = layerNames.empty() ? 32 : int(std::min<size_t>(layerNames.size(), 32));
    for (int bit = 0; bit < shown; ++bit)
        ImGui::CheckboxFlags(layer_name(bit).c_str(), &layers, 1u << bit);
    ImGui::EndCombo();
    return layers != before;
}

void debug::entity_field(Engine& engine, const char* label, ecs::Entity e)
{
    if (!engine.world().alive(e))
    {
        ImGui::TextDisabled("%s: none", label);
        return;
    }

    char id[32];
    std::snprintf(id, sizeof(id), " %u", e.index);
    if (ImGui::Button((std::string(label) + ": " + entity_name(engine, e) + id).c_str()))
        select_entity(e);
}

void debug::draw_components(Engine& engine, ecs::Entity e)
{
    add_engine_types();
    for (const ComponentUi& ui : componentUis)
    {
        void* component = ui.find(engine.world(), e);
        if (!component || !ImGui::CollapsingHeader(ui.title.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
            continue;

        ImGui::PushID(ui.title.c_str());
        ui.draw(engine, component);
        ImGui::PopID();
    }
}
