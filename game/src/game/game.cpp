#include "game/game.hpp"

#include "debug/debug_ui.hpp"
#include "formats/bfres/bfres_file.hpp"
#include "formats/sarc.hpp"
#include "formats/sarc_file_operator.hpp"
#include "fx/particle.hpp"
#include "game/actions.hpp"
#include "game/map/map.hpp"
#include "game/paint.hpp"
#include "game/states/boot_state.hpp"
#include "game/states/game_state.hpp"
#include "game/states/match_scene.hpp"
#include "graphics/model.hpp"
#include "graphics/primitive.hpp"
#include "scene/transform.hpp"

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <span>
#include <string>
#include <tuple>
#include <variant>

static graphics::ShaderHandle defaultShader;

void SplatGame::on_init(Engine& engine)
{
    SplatActions actions;
    actions.register_with(engine.actions());
    actions.default_bindings(engine.actions());
    engine.filesystem().register_file_operator(SARCFileOperator::initialize(engine));

    graphics::RenderMgr* renderer = &engine.renderer();
    engine.add_world_hook(
        [renderer](ecs::World& w)
        {
            w.on_remove<EnvProbe>([renderer](ecs::Entity, EnvProbe& p) { renderer->destroy_texture(p.cube); });
            w.on_remove<SunShadow>([renderer](ecs::Entity, SunShadow& s)
                                   { renderer->destroy_render_target(s.target); });
        });

    auto shader_descriptor = graphics::ShaderDescriptor{};
    shader_descriptor.vertexSource = engine.filesystem().read_file_str("assets/shaders/basic.vert");
    shader_descriptor.fragmentSource = engine.filesystem().read_file_str("assets/shaders/basic.frag");
    currentGameState = (std::make_unique<BootState>());

    defaultShader = engine.renderer().create_shader(shader_descriptor);
    shaderWatcher.watch(engine, defaultShader, "assets/shaders/basic.vert", "assets/shaders/basic.frag");

    auto& rr = engine.renderer();
    const auto shadowShader = rr.create_shader(
        {engine.filesystem().read_file_str("assets/shaders/basic.vert"), "#version 440 core\nvoid main() {}\n"});
    const auto shadowMat = rr.create_material(shadowShader);
    rr.set_material_render_params(shadowMat, {.blend = false, .depthWrite = true, .cullBack = false});
    rr.set_shadow_material(shadowMat);

    const auto postVert = engine.filesystem().read_file_str("assets/shaders/post.vert");
    rr.set_post_shaders(
        rr.create_shader({postVert, engine.filesystem().read_file_str("assets/shaders/post_bright.frag")}),
        rr.create_shader({postVert, engine.filesystem().read_file_str("assets/shaders/post_blur.frag")}),
        rr.create_shader({postVert, engine.filesystem().read_file_str("assets/shaders/post_composite.frag")}));

    rr.set_exposure_shaders(
        rr.create_shader({postVert, engine.filesystem().read_file_str("assets/shaders/post_lum.frag")}),
        rr.create_shader({postVert, engine.filesystem().read_file_str("assets/shaders/post_adapt.frag")}));

    rr.set_ui_shader(rr.create_shader({engine.filesystem().read_file_str("assets/shaders/ui.vert"),
                                       engine.filesystem().read_file_str("assets/shaders/ui.frag")}));

    engine.models().set_material_resolver(
        [&](const graphics::MaterialData& md, std::span<const graphics::TextureHandle> textures)
        {
            auto& r = engine.renderer();
            auto h = r.create_material(defaultShader);

            const math::vec3 white{1.0f, 1.0f, 1.0f};
            r.set_material_param(h, "albedo_tex_color", white);
            r.set_material_param(h, "transparency", 1.0f);
            r.set_material_param(h, "specular_color", white);
            r.set_material_param(h, "specular_intensity", 0.5f);
            r.set_material_param(h, "specular_roughness", 0.5f);
            r.set_material_param(h, "specular_fresnel_i", 1.0f);
            r.set_material_param(h, "emission_color", white);
            r.set_material_param(h, "edge_light_color", white);
            r.set_material_param(h, "edge_light_sharpness", 0.3f);
            r.set_material_param(h, "edge_light_rim_i", 1.0f);
            r.set_material_param(h, "transmit_edge_power", 1.5f);
            r.set_material_param(h, "albedo_emission_power", 1.0f);
            r.set_material_param(h, "light_fresnel_power", 2.0f);
            r.set_material_param(h, "normal_map_weight", 1.0f);
            r.set_material_param(h, "team_color", math::vec3{1.0f, 0.45f, 0.1f});
            r.set_material_param(h, "enable_specular", 1);
            for (const char* idx :
                 {"tex_idx_transmit", "tex_idx_team", "tex_idx_emission", "tex_idx_multi_a", "tex_idx_two_color"})
                r.set_material_param(h, idx, -1);

            if (auto it = md.params.find("baseColor"); it != md.params.end())
            {
                const auto c = std::get<math::vec4>(it->second);
                r.set_material_param(h, "albedo_tex_color", math::vec3{c.x, c.y, c.z});
                r.set_material_param(h, "transparency", c.w);
            }
            if (auto it = md.params.find("roughness"); it != md.params.end())
                r.set_material_param(h, "specular_roughness", std::get<float>(it->second));
            if (auto it = md.params.find("emissive"); it != md.params.end())
            {
                const auto e = std::get<math::vec3>(it->second);
                if (e.x + e.y + e.z > 0.0f)
                {
                    r.set_material_param(h, "enable_emission", 1);
                    r.set_material_param(h, "emission_intensity", 1.0f);
                    r.set_material_param(h, "emission_color", e);
                    r.set_material_param(h, "enable_emission_map", md.textures.contains("_e0") ? 1 : 0);
                }
            }
            if (md.textures.contains("_n0"))
                r.set_material_param(h, "enable_normal_map", 1);

            r.set_material_render_params(h, md.state);
            r.set_material_param(h, "alpha_test", md.state.blend ? 0 : 1);

            for (const auto& [name, value] : md.params)
                std::visit([&](const auto& v) { r.set_material_param(h, name, v); }, value);
            for (const auto& [sampler, index] : md.textures)
                r.set_material_texture(h, sampler, textures[index]);

            if (md.state.sceneColor)
                r.set_material_texture(h, "colorBuffer", r.scene_color_texture());

            if (md.name.size() > 4 && md.name.starts_with("VR") && md.name[3] == '_')
            {
                graphics::RenderState s = md.state;
                s.background = true;
                s.depthWrite = false;
                s.cullBack = false;
                r.set_material_render_params(h, s);
                r.set_material_param(h, "unlit", 1);
                r.set_material_param(h, "alpha_test", 0);
            }

            if (md.name.ends_with("M_Eye"))
            {
                r.set_material_param(h, "use_eye_color", 1);
                r.set_material_param(h, "eye_color", math::vec4{1.0f, 0.2f, 0.0f, 1.0f});
            }

            if (auto cc = md.textures.find("_cc0"); cc != md.textures.end())
                for (int g = 0; g < 5; ++g)
                    if (auto gs = md.textures.find("_g" + std::to_string(g));
                        gs != md.textures.end() && gs->second == cc->second)
                        r.set_material_param(h, "tex_idx_two_color", g);

            return h;
        });

    setup_primitives(engine);

    ui = std::make_unique<ui::UiContext>(engine);
    overlay = std::make_unique<ui::ScreenOverlay>(*ui);
    overlay->cover_now();

    currentGameState = (std::make_unique<BootState>());

    currentGameState->on_enter(*this, engine);

    auto& r = engine.renderer();
    auto& fs = engine.filesystem();

    fx::PaintShaders paintShaders;
    paintShaders.bake = r.create_shader(
        {fs.read_file_str("assets/shaders/paint_bake.vert"), fs.read_file_str("assets/shaders/paint_bake.frag")});
    paintShaders.splat = r.create_compute_shader({fs.read_file_str("assets/shaders/paint_splat.comp")});
    paintShaders.extend = r.create_compute_shader({fs.read_file_str("assets/shaders/paint_extend.comp")});
    paintShaders.query = r.create_compute_shader({fs.read_file_str("assets/shaders/paint_query.comp")});
    paint = std::make_unique<fx::PaintMgr>(r, paintShaders);
    auto playerPack = static_cast<SarcArchive*>(fs.read_file_auto("G:/Pack/Player.pack"));
    const BfresModel stamps =
        playerPack->require("Model/PaintTexture.szs").get_archive()->require("Output.bfres").get_bfres()->parse();
    paint->set_stamps(stamps.textures);

    paint->resolvePaintable = [&engine](ecs::Entity e) -> fx::PaintableObject*
    {
        auto& w = engine.world();
        const Map* m = w.try_get<Map>(e);
        return m ? w.try_get<fx::PaintableObject>(m->model) : nullptr;
    };

    fx::ParticleShaderContainer particleShaders;
    particleShaders.emit = r.create_compute_shader({fs.read_file_str("assets/shaders/particle_emit.comp")});
    particleShaders.update = r.create_compute_shader({fs.read_file_str("assets/shaders/particle_update.comp")});
    particleShaders.render = r.create_shader(
        {fs.read_file_str("assets/shaders/particle.vert"), fs.read_file_str("assets/shaders/particle.frag")});
    particles = std::make_unique<fx::ParticleMgr>(r, particleShaders);

    particles->onHit = [this, &engine](const fx::ParticleHit& h)
    {
        if (h.bounce != 0)
            return;

        auto& w = engine.world();
        const InkEmitter* ink = w.try_get<InkEmitter>(h.emitter);
        if (!ink)
            return;

        if (fx::PaintableObject* target = paint->resolvePaintable(h.hitEntity))
        {
            const int stamp = ink->stamps.empty() ? -1 : ink->stamps[next_stamp(ink->stamps.size())];
            math::vec3 dir{};
            if (const auto* wt = w.try_get<scene::WorldTransform>(h.emitter))
                dir = math::transform_dir(wt->matrix, {0, 0, 1});
            paint->apply_paint(*target, h.position, h.normal, ink->color, ink->splatSize, stamp, dir, ink->heightRange);
            const float radius = stamp >= 0 ? ink->splatSize * paint->stampScale : ink->splatSize;
            splatPoints.paint(ink->owner, ink->color, h.position, h.normal, radius * 0.6f);
        }
    };

    shaderWatcher.watch(engine, paintShaders.bake, "assets/shaders/paint_bake.vert", "assets/shaders/paint_bake.frag");
    shaderWatcher.watch_compute(engine, paintShaders.splat, "assets/shaders/paint_splat.comp");
    shaderWatcher.watch_compute(engine, particleShaders.update, "assets/shaders/particle_update.comp");
}

void SplatGame::on_update(Engine& engine, double rawDt)
{
    const double dt = std::min(rawDt, 0.1);
    shaderWatcher.poll(engine, dt);
    if (cachedGameState)
    {
        currentGameState->on_exit(*this, engine);
        currentGameState = std::move(cachedGameState);
        cachedGameState = nullptr;
        commandBuffer.clear();
        currentGameState->on_enter(*this, engine);
    }

    currentGameState->on_update(*this, engine, dt);
    if (overlay)
        overlay->update(float(dt));

    commandBuffer.apply(engine.world());

    debug::updateDebugMenu(engine, rawDt);
}

void SplatGame::on_fixed_update(Engine& engine, double d)
{
    currentGameState->on_fixed_update(*this, engine, d);

    commandBuffer.apply(engine.world());
}

void SplatGame::load_new_state(std::unique_ptr<GameState> state) { cachedGameState = std::move(state); }

void SplatGame::on_render(Engine& engine, double alpha)
{
    auto& win = engine.window();

    currentGameState->on_render(*this, engine, alpha);
    if (overlay)
        overlay->draw(engine.renderer());
}
