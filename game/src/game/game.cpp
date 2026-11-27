#include "game/game.hpp"

#include "debug/debug_ui.hpp"
#include "formats/bfres/bfres_file.hpp"
#include "formats/sarc.hpp"
#include "fx/particle.hpp"
#include "game/actions.hpp"
#include "game/map/map.hpp"
#include "game/paint.hpp"
#include "game/states/boot_state.hpp"
#include "game/states/game_state.hpp"
#include "game/states/match_scene.hpp"
#include "graphics/model.hpp"
#include "graphics/primitive.hpp"
#include "io/sarc_file_operator.hpp"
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

    currentGameState = (std::make_unique<BootState>());

    defaultShader = engine.renderer().create_shader({"basic"});

    auto& rr = engine.renderer();
    const auto shadowShader = rr.create_shader({"shadow"});
    const auto shadowMat = rr.create_material(shadowShader);
    rr.set_material_render_params(shadowMat, {.blend = false, .depthWrite = true, .cullBack = false});
    rr.set_shadow_material(shadowMat);

    rr.set_post_shaders(rr.create_shader({"post_bright"}), rr.create_shader({"post_blur"}),
                        rr.create_shader({"post_composite"}));
    rr.set_exposure_shaders(rr.create_shader({"post_lum"}), rr.create_shader({"post_adapt"}));
    rr.set_ui_shader(rr.create_shader({"ui"}));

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
    paintShaders.bake = r.create_shader({"paint_bake"});
    paintShaders.splat = r.create_compute_shader({"paint_splat"});
    paintShaders.extend = r.create_compute_shader({"paint_extend"});
    paintShaders.query = r.create_compute_shader({"paint_query"});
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
    particleShaders.emit = r.create_compute_shader({"particle_emit"});
    particleShaders.update = r.create_compute_shader({"particle_update"});
    particleShaders.render = r.create_shader({"particle"});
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
}

void SplatGame::on_update(Engine& engine, double rawDt)
{
    const double dt = std::min(rawDt, 0.1);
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
