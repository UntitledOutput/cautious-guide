#include "debug/debug_ui.hpp"
#include "debug/editor_ui.hpp"
#include "debug/ui_style.hpp"

#include "core/engine.hpp"
#include "graphics/model.hpp"
#include "graphics/model_renderer.hpp"
#include "graphics/primitive.hpp"
#include "physics/world.hpp"
#include "scene/hierarchy.hpp"
#include "scene/transform.hpp"

#include <imgui.h>
#include <SDL_scancode.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <random>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace
{
    bool isDebugMenuOpen = false;
    bool showPhysicsDebug = false;
    bool showEntities = false;
    ecs::Entity selectedEntity = ecs::null_entity;
    std::string entityFilter;
    graphics::MaterialHandle debugMaterial = UINT32_MAX;
    int debugView = 0;
    int viewBeforeCapture = 0;
    int captureAllIndex = -1;
    std::string captureAllDir;
    std::string lastScreenshot;
    std::string lastVideo;
    std::string popup_text;
    std::vector<std::pair<std::string, std::function<void()>>> menuButtons;

    std::vector<std::string> viewNames{"Final"};
    std::function<void(Engine&, int)> viewApply;

    std::string make_guid()
    {
        static std::mt19937_64 rng{std::random_device{}()};
        std::uniform_int_distribution<int> nibble(0, 15);
        const char* hex = "0123456789abcdef";
        std::string s;
        for (int i = 0; i < 32; ++i)
        {
            if (i == 8 || i == 12 || i == 16 || i == 20)
                s += '-';
            int v = nibble(rng);
            if (i == 12)
                v = 4;
            if (i == 16)
                v = (v & 3) | 8;
            s += hex[v];
        }
        return s;
    }

    void apply_view(Engine& engine)
    {
        if (debugView >= int(viewNames.size()))
            debugView = 0;
        if (viewApply)
            viewApply(engine, debugView);
    }

    void step_capture_all(Engine& engine)
    {
        if (captureAllIndex < 0)
            return;

        if (captureAllIndex >= int(viewNames.size()))
        {
            debugView = viewBeforeCapture;
            captureAllIndex = -1;
            lastScreenshot = captureAllDir;
            return;
        }

        std::string name = viewNames[captureAllIndex];
        for (char& c : name)
            if (c == ' ' || c == '/')
                c = '_';
        char prefix[8];
        std::snprintf(prefix, sizeof(prefix), "%02d_", captureAllIndex);

        debugView = captureAllIndex;
        engine.renderer().request_screenshot(captureAllDir + "/" + prefix + name + ".png");
        ++captureAllIndex;
    }

    math::mat4 trs(math::vec3 p, math::vec3 s) { return math::translate(p) * math::scale(s); }

    void draw_colliders(Engine& engine)
    {
        engine.world().view<scene::Transform, physics::Collider>().each(
            [&](ecs::Entity, scene::Transform& t, physics::Collider& c)
            {
                const math::vec3 p = t.position + c.offset;
                switch (c.shape)
                {
                    case physics::ShapeType::Sphere:
                    {
                        const float r = c.sphere.radius;
                        debug::draw(engine, PrimitiveType::Sphere, trs(p, {r, r, r}));
                        break;
                    }
                    case physics::ShapeType::Capsule:
                    {
                        const float r = c.capsule.radius, hh = c.capsule.halfHeight;
                        debug::draw(engine, PrimitiveType::Sphere, trs(p + math::vec3{0, hh, 0}, {r, r, r}));
                        debug::draw(engine, PrimitiveType::Sphere, trs(p - math::vec3{0, hh, 0}, {r, r, r}));
                        debug::draw(engine, PrimitiveType::Cylinder, trs(p, {r * 2, hh, r * 2}));
                        break;
                    }
                    case physics::ShapeType::AABB:
                        debug::draw(engine, PrimitiveType::Cube, trs(p, c.box.halfExtents));
                        break;
                    default:
                        break;
                }
            });
    }

    std::string entity_name(Engine& engine, ecs::Entity e)
    {
        ecs::World& w = engine.world();
        if (const auto* name = w.try_get<ecs::Name>(e); name && !name->value.empty())
            return name->value;

        const auto* renderer = w.try_get<ModelRenderer>(e);
        if (!renderer || !engine.models().alive(renderer->model))
            return "Entity";

        // models from a file are named after their path
        const std::string& key = engine.models().get(renderer->model).name;
        std::string name = key.substr(key.rfind('/') + 1);
        if (const size_t ext = name.find(".szs"); ext != std::string::npos)
            name.erase(ext, 4);
        return name.empty() ? "Model" : name;
    }

    bool entity_matches(const std::string& name, ecs::Entity e)
    {
        const std::string text = name + " " + std::to_string(e.index);
        const auto same = [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); };
        return std::search(text.begin(), text.end(), entityFilter.begin(), entityFilter.end(), same) != text.end();
    }

    void draw_entity_node(Engine& engine, ecs::Entity e, bool withChildren)
    {
        ecs::World& w = engine.world();
        const scene::Hierarchy* h = w.try_get<scene::Hierarchy>(e);
        const bool hasChildren = withChildren && h && h->firstChild != ecs::null_entity;

        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick |
                                   ImGuiTreeNodeFlags_SpanAvailWidth;
        if (!hasChildren)
            flags |= ImGuiTreeNodeFlags_Leaf;
        if (e == selectedEntity)
            flags |= ImGuiTreeNodeFlags_Selected;

        ImGui::PushID(int(e.index));
        const bool open = ImGui::TreeNodeEx("##node", flags, "%s", entity_name(engine, e).c_str());
        if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
            selectedEntity = e;
        ImGui::SameLine();
        ImGui::TextDisabled("%u", e.index);

        if (open)
        {
            if (hasChildren)
                for (ecs::Entity c = h->firstChild; c != ecs::null_entity; c = w.get<scene::Hierarchy>(c).nextSibling)
                    draw_entity_node(engine, c, true);
            ImGui::TreePop();
        }
        ImGui::PopID();
    }

    void draw_entity_list(Engine& engine)
    {
        ecs::World& w = engine.world();
        w.each_alive(
            [&](ecs::Entity e)
            {
                // a search shows a flat list
                if (!entityFilter.empty())
                {
                    if (entity_matches(entity_name(engine, e), e))
                        draw_entity_node(engine, e, false);
                    return;
                }

                const scene::Hierarchy* h = w.try_get<scene::Hierarchy>(e);
                if (!h || h->parent == ecs::null_entity)
                    draw_entity_node(engine, e, true);
            });
    }

    void draw_collider_info(const physics::Collider& c)
    {
        ImGui::SeparatorText("Collider");
        switch (c.shape)
        {
            case physics::ShapeType::Sphere:
                ImGui::Text("Sphere, radius %.2f", c.sphere.radius);
                break;
            case physics::ShapeType::Capsule:
                ImGui::Text("Capsule, radius %.2f, half height %.2f", c.capsule.radius, c.capsule.halfHeight);
                break;
            case physics::ShapeType::AABB:
                ImGui::Text("Box, half size %.2f %.2f %.2f", c.box.halfExtents.x, c.box.halfExtents.y,
                            c.box.halfExtents.z);
                break;
            default:
                ImGui::Text("Mesh %u", c.mesh.id);
                break;
        }
        ImGui::Text("Offset %.2f %.2f %.2f", c.offset.x, c.offset.y, c.offset.z);
        ImGui::Text("Layer 0x%x, hits 0x%x%s", c.layer, c.mask, c.isTrigger ? ", trigger" : "");
    }

    void draw_entity_inspector(Engine& engine)
    {
        ecs::World& w = engine.world();
        const ecs::Entity e = selectedEntity;
        if (!w.alive(e))
        {
            ImGui::TextDisabled("Pick an entity");
            return;
        }

        ImGui::TextUnformatted(entity_name(engine, e).c_str());
        ImGui::TextDisabled("%u, generation %u", e.index, e.generation);

        const scene::Hierarchy* h = w.try_get<scene::Hierarchy>(e);
        if (h && h->parent != ecs::null_entity)
        {
            if (ImGui::Button(("Parent: " + entity_name(engine, h->parent)).c_str()))
                selectedEntity = h->parent;
            if (h->parentNode != UINT32_MAX)
                ImGui::TextDisabled("attached to bone %u", h->parentNode);
        }

        if (auto* t = w.try_get<scene::Transform>(e))
        {
            ImGui::SeparatorText("Transform");
            ImGui::DragFloat3("Position", &t->position.x, 0.05f);
            if (ImGui::DragFloat4("Rotation", &t->rotation.x, 0.005f, -1.0f, 1.0f))
                t->rotation = math::normalize(t->rotation);
            ImGui::DragFloat3("Scale", &t->scale.x, 0.01f);
        }

        if (auto* renderer = w.try_get<ModelRenderer>(e))
        {
            ImGui::SeparatorText("Model");
            if (engine.models().alive(renderer->model))
            {
                const auto& asset = engine.models().get(renderer->model);
                ImGui::TextWrapped("%s", asset.name.c_str());
                ImGui::TextDisabled("%zu parts, %zu bones", asset.parts.size(), asset.nodes.size());
            }
            ImGui::Checkbox("Visible", &renderer->visible);
            ImGui::Checkbox("Casts shadow", &renderer->castShadow);
        }

        if (const auto* collider = w.try_get<physics::Collider>(e))
            draw_collider_info(*collider);
    }

    void draw_entity_window(Engine& engine)
    {
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(ImVec2(viewport->Pos.x + 10.0f, viewport->Pos.y + 10.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(debug::ui_px(640.0f), debug::ui_px(480.0f)), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Entities", &showEntities))
        {
            const float half = ImGui::GetContentRegionAvail().x * 0.5f;
            if (ImGui::BeginChild("##list", ImVec2(half, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeX))
            {
                ImGui::SetNextItemWidth(-FLT_MIN);
                debug::input_string("##filter", entityFilter, "search");
                ImGui::TextDisabled("%zu entities", engine.world().alive_count());
                if (ImGui::BeginChild("##tree"))
                    draw_entity_list(engine);
                ImGui::EndChild();
            }
            ImGui::EndChild();
            ImGui::SameLine();
            if (ImGui::BeginChild("##inspector", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders))
            {
                ImGui::PushItemWidth(-debug::ui_px(80.0f));
                draw_entity_inspector(engine);
                ImGui::PopItemWidth();
            }
            ImGui::EndChild();
        }
        ImGui::End();
    }
}

void debug::show_entities(bool show) { showEntities = show; }

void debug::add_menu_button(std::string label, std::function<void()> action)
{
    for (auto& [name, fn] : menuButtons)
        if (name == label)
        {
            fn = std::move(action);
            return;
        }
    menuButtons.emplace_back(std::move(label), std::move(action));
}

void debug::set_debug_views(std::vector<std::string> names, std::function<void(Engine&, int)> apply)
{
    viewNames = names.empty() ? std::vector<std::string>{"Final"} : std::move(names);
    viewApply = std::move(apply);
    debugView = 0;
}

void debug::show_popup(std::string msg) {
    ImGui::OpenPopup("main_popup");
    popup_text = msg;
}

void debug::updateDebugMenu(Engine& engine, float, bool enabled)
{
    ImVec2 center = ImGui::GetMainViewport()->GetCenter();

    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

    if (ImGui::BeginPopupModal("main_popup", NULL, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text(popup_text.c_str());
        ImGui::Separator();
        if (ImGui::MenuItem("Ok")) { ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }

    if (!enabled)
    {
        showPhysicsDebug = false;
        isDebugMenuOpen = false;
        return;
    }

    if (showPhysicsDebug)
        draw_colliders(engine);

    if (showEntities)
        draw_entity_window(engine);

    step_capture_all(engine);
    apply_view(engine);

    if (engine.input().key_press(SDL_SCANCODE_APOSTROPHE))
        isDebugMenuOpen = !isDebugMenuOpen;

    if (!isDebugMenuOpen)
        return;

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(viewport->Pos.x + viewport->Size.x - 10.0f, viewport->Pos.y + 10.0f),
                            ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("debug hotmenu", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize);

    ImGui::Text("FPS: %.1f", ImGui::GetIO().Framerate);
    ImGui::Text("Draw Calls: %d", engine.renderer().draw_call_count());
    bool cull = engine.renderer().culling();
    if (ImGui::Checkbox("Frustum Culling", &cull))
        engine.renderer().set_culling(cull);
    bool freeze = engine.renderer().culling_frozen();
    if (ImGui::Checkbox("Freeze Frustum", &freeze))
        engine.renderer().set_culling_frozen(freeze);
    ImGui::Text("Culled: %u", engine.renderer().culled_count());
    ImGui::Checkbox("Show Physics Debug", &showPhysicsDebug);
    ImGui::Checkbox("Show Entities", &showEntities);
    if (engine.network().state() == net::Connected)
    {
        const net::PeerStats stats = engine.network().stats();
        ImGui::Text("Ping: %u ms (+/- %u), loss %.1f%%", stats.pingMs, stats.jitterMs, stats.packetLoss * 100.0f);
        ImGui::Text("Network: %.1f KB/s up, %.1f KB/s down", float(stats.sentBytesPerSecond) / 1024.0f,
                    float(stats.receivedBytesPerSecond) / 1024.0f);
    }

    if (ImGui::Button("Screenshot"))
    {
        std::filesystem::create_directories("screenshots");
        lastScreenshot = "screenshots/" + make_guid() + ".png";
        engine.renderer().request_screenshot(lastScreenshot);
    }
    if (!lastScreenshot.empty())
        ImGui::TextDisabled("%s", lastScreenshot.c_str());

    ImGui::BeginDisabled(captureAllIndex >= 0);
    if (ImGui::Button("Screenshot All Views"))
    {
        captureAllDir = "screenshots/" + make_guid();
        std::filesystem::create_directories(captureAllDir);
        viewBeforeCapture = debugView;
        captureAllIndex = 0;
    }

    {
        auto& vr = engine.renderer().video_recorder();
        if (!vr.recording())
        {
            if (ImGui::Button("Record Video"))
            {
                std::filesystem::create_directories("videos");
                lastVideo = "videos/" + make_guid() + ".mp4";
                const ImGuiIO& io = ImGui::GetIO();
                const int fw = int(io.DisplaySize.x * io.DisplayFramebufferScale.x);
                const int fh = int(io.DisplaySize.y * io.DisplayFramebufferScale.y);
                if (!vr.start(lastVideo, fw, fh, 60))
                    lastVideo = vr.error();
            }
        }
        else if (ImGui::Button("Stop Recording"))
            vr.stop();
        if (!lastVideo.empty())
            ImGui::TextDisabled("%s", lastVideo.c_str());
    }

    ImGui::SetNextItemWidth(ui_px(160.0f));
    ImGui::Combo(
        "View", &debugView,
        [](void*, int i) { return viewNames[size_t(i)].c_str(); }, nullptr, int(viewNames.size()));
    ImGui::EndDisabled();
    if (captureAllIndex >= 0)
        ImGui::TextDisabled("capturing %d / %d", captureAllIndex, int(viewNames.size()));

    if (!menuButtons.empty())
    {
        ImGui::Separator();
        for (const auto& [label, action] : menuButtons)
            if (ImGui::Button(label.c_str()))
                action();
    }

    ImGui::Separator();
    draw_ui_style_picker();

    if (ImGui::CollapsingHeader("Audio")) {
        for (int i = 0; i < (int)audio::SoundGroup::Count; ++i) {
            float v = engine.audio().get_group_volume((audio::SoundGroup)i);
            if (ImGui::SliderFloat(std::format("Channel {}",i).c_str(), &v, 0.0f, 1.0f)) {
                engine.audio().set_group_volume((audio::SoundGroup)i, v);
            }
        }
    }

    ImGui::End();
    ImGui::PopStyleVar();
}

void debug::draw(Engine& engine, PrimitiveType type, math::mat4 matrix)
{
    if (debugMaterial == UINT32_MAX)
    {
        auto& r = engine.renderer();
        debugMaterial = r.create_material(r.create_shader({"debug"}));
        r.set_material_render_params(debugMaterial,
                                     {.blend = false, .depthWrite = false, .cullBack = false, .wireframe = true});
    }

    const auto model = get_primitive(type, engine);
    if (model == graphics::invalid_model)
        return;

    graphics::submit_model(engine.renderer(), engine.models().get(model), matrix,
                           std::span<const graphics::MaterialHandle>{&debugMaterial, 1});
}

void debug::draw_shader_errors(Engine& engine)
{
    const auto& errors = engine.renderer().shader_errors();
    if (errors.empty())
        return;
    ImGui::SetNextWindowSize(ImVec2(640, 320), ImGuiCond_FirstUseEver);
    ImGui::Begin("Shader errors");
    ImGui::TextDisabled("the last working version of each shader stays active");
    for (const auto& e : errors)
    {
        ImGui::SeparatorText(e.program.c_str());
        ImGui::TextUnformatted(e.log.c_str());
    }
    ImGui::End();
}
