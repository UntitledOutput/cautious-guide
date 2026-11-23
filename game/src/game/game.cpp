#include "game/game.hpp"

#include "game/input.hpp"
#include "graphics/model.hpp"
#include "graphics/primitive.hpp"
#include "loaders/bfres/bfres.hpp"
#include "loaders/bfres/sarc.hpp"
#include "states/main_state.hpp"
#include "states/state_base.hpp"
#include "fx/particle.hpp"
#include "game/components/map.hpp"
#include "game/components/paint.hpp"

#include <filesystem>
#include <functional>

#include "core/components/transform.hpp"

struct WatchedShader
{
    std::vector<std::string> paths;
    std::function<bool(std::string*)> reload;
    std::filesystem::file_time_type stamp{};
};
static std::vector<WatchedShader> watchedShaders;
static double shaderWatchTimer = 0.0;

static std::filesystem::file_time_type newest_write(Engine& engine, const std::vector<std::string>& paths)
{
    std::filesystem::file_time_type t{};
    for (const auto& p : paths)
    {
        std::error_code ec;
        const auto w = std::filesystem::last_write_time(engine.filesystem().resolve_path(p), ec);
        if (!ec && w > t)
            t = w;
    }
    return t;
}

static void watch_shader(Engine& engine, graphics::ShaderHandle h, std::string vert, std::string frag)
{
    WatchedShader w;
    w.paths = {vert, frag};
    w.reload = [&engine, h, vert, frag](std::string* err)
    {
        var& fs = engine.filesystem();
        return engine.renderer().reload_shader(h, {fs.read_file_str(vert), fs.read_file_str(frag)}, err);
    };
    w.stamp = newest_write(engine, w.paths);
    watchedShaders.push_back(std::move(w));
}

static void watch_compute_shader(Engine& engine, graphics::ComputeShaderHandle h, std::string path)
{
    WatchedShader w;
    w.paths = {path};
    w.reload = [&engine, h, path](std::string* err)
    { return engine.renderer().reload_compute_shader(h, {engine.filesystem().read_file_str(path)}, err); };
    w.stamp = newest_write(engine, w.paths);
    watchedShaders.push_back(std::move(w));
}

static void poll_shaders(Engine& engine, double dt)
{
    shaderWatchTimer += dt;
    if (shaderWatchTimer < 0.5)
        return;
    shaderWatchTimer = 0.0;

    for (auto& w : watchedShaders)
    {
        const auto t = newest_write(engine, w.paths);
        if (t == w.stamp)
            continue;
        w.stamp = t;

        std::string err;
        bool ok = false;
        try
        {
            ok = w.reload(&err);
        }
        catch (const std::exception& e)
        {
            err = e.what();
        } // file mid-save etc

        if (ok)
            std::printf("[shader] reloaded %s\n", w.paths.back().c_str());
        else
            std::printf("[shader] reload failed, keeping the old one:\n%s\n", err.c_str());
    }
}

static graphics::ShaderHandle defaultShader;

void SplatGame::on_init(Engine& engine)
{
    SplatActions actions;
    actions.register_with(engine.actions());
    actions.default_bindings(engine.actions());
    engine.filesystem().register_file_operator( SARCFileOperator::initialize(engine) );

    var shader_descriptor = graphics::ShaderDescriptor{};
    shader_descriptor.vertexSource = engine.filesystem().read_file_str("assets/shaders/basic.vert");
    shader_descriptor.fragmentSource = engine.filesystem().read_file_str("assets/shaders/basic.frag");
    currentGameState = (std::make_unique<BootState>());

    defaultShader = engine.renderer().create_shader(shader_descriptor);
    watch_shader(engine, defaultShader, "assets/shaders/basic.vert", "assets/shaders/basic.frag");

    var& rr = engine.renderer();
    const var shadowShader = rr.create_shader(
        {engine.filesystem().read_file_str("assets/shaders/basic.vert"), "#version 440 core\nvoid main() {}\n"});
    const var shadowMat = rr.create_material(shadowShader);
    rr.set_material_render_params(shadowMat, {.blend = false, .depthWrite = true, .cullBack = false});
    rr.set_shadow_material(shadowMat);

    const var postVert = engine.filesystem().read_file_str("assets/shaders/post.vert");
    rr.set_post_shaders(
        rr.create_shader({postVert, engine.filesystem().read_file_str("assets/shaders/post_bright.frag")}),
        rr.create_shader({postVert, engine.filesystem().read_file_str("assets/shaders/post_blur.frag")}),
        rr.create_shader({postVert, engine.filesystem().read_file_str("assets/shaders/post_composite.frag")}));

    rr.set_exposure_shaders(
    rr.create_shader({postVert, engine.filesystem().read_file_str("assets/shaders/post_lum.frag")}),
    rr.create_shader({postVert, engine.filesystem().read_file_str("assets/shaders/post_adapt.frag")}));

    engine.models().set_material_resolver(
        [&](const graphics::MaterialData& md, std::span<const graphics::TextureHandle> textures)
        {
            var& r = engine.renderer();
            var h = r.create_material(defaultShader);

            // defaults for models that don't come with gambit params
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
            r.set_material_param(h, "enable_fog", 1);
            for (const char* idx : {"tex_idx_transmit", "tex_idx_team", "tex_idx_emission", "tex_idx_multi_a"})
                r.set_material_param(h, idx, -1);

            // gltf names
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

            // bfres params/options override the defaults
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

            if (md.name == "M_Body" && md.textures.contains("_tc0"))
            {
                for (const auto& [sampler, index] : md.textures)
                    std::printf("squid %s -> %s\n", sampler.c_str(), md.t[index].c_str());
                for (const char* k : {"tex_idx_team", "tex_idx_transmit", "tex_idx_emission", "tex_idx_multi_a",
                                      "gambit_enable_team_color", "gambit_enable_team_color_transmit"})
                    if (auto it = md.params.find(k); it != md.params.end())
                        std::visit(
                            [&](const auto& v)
                            {
                                if constexpr (std::is_same_v<std::decay_t<decltype(v)>, int>)
                                    std::printf("  %s = %d\n", k, v);
                            },
                            it->second);
            }

            return h;
        });
    
    setup_primitives(engine);

    currentGameState = (std::make_unique<BootState>());

    currentGameState->on_enter(*this, engine);

    var& r = engine.renderer();
    var& fs = engine.filesystem();

    fx::PaintShaders paintShaders;
    paintShaders.bake = r.create_shader(
        {fs.read_file_str("assets/shaders/paint_bake.vert"), fs.read_file_str("assets/shaders/paint_bake.frag")});
    paintShaders.splat = r.create_compute_shader({fs.read_file_str("assets/shaders/paint_splat.comp")});
    paintShaders.extend = r.create_compute_shader({fs.read_file_str("assets/shaders/paint_extend.comp")});
    paintShaders.query = r.create_compute_shader({fs.read_file_str("assets/shaders/paint_query.comp")});
    paint = std::make_unique<fx::PaintMgr>(r, paintShaders);
    var playerPack = static_cast<SarcArchive*>(fs.read_file_auto("G:/Pack/Player.pack"));
    const BfresModel stamps =
        playerPack->require("Model/PaintTexture.szs").get_archive()->require("Output.bfres").get_bfres()->parse();
    paint->set_stamps(stamps.textures);

    paint->resolvePaintable = [&engine](ecs::Entity e) -> fx::PaintableObject*
    {
        var& w = engine.world();
        const Map* m = w.try_get<Map>(e);
        return m ? w.try_get<fx::PaintableObject>(m->model) : nullptr;
    };

    fx::ParticleShaderContainer particleShaders;
    particleShaders.emit   = r.create_compute_shader({fs.read_file_str("assets/shaders/particle_emit.comp")});
    particleShaders.update = r.create_compute_shader({fs.read_file_str("assets/shaders/particle_update.comp")});
    particleShaders.render = r.create_shader(
        {fs.read_file_str("assets/shaders/particle.vert"), fs.read_file_str("assets/shaders/particle.frag")});
    particles = std::make_unique<fx::ParticleMgr>(r, particleShaders);

    particles->onHit = [this, &engine](const fx::ParticleHit& h)
    {
        if (h.bounce != 0)               // paint on first impact only
            return;

        var& w = engine.world();         // look it up each call: regen_world() replaces it
        const InkEmitter* ink = w.try_get<InkEmitter>(h.emitter);
        if (!ink)
            return;

        if (fx::PaintableObject* target = paint->resolvePaintable(h.hitEntity))
        {
            const int stamp = ink->stamps.empty() ? -1 : ink->stamps[std::rand() % ink->stamps.size()];
            math::vec3 dir{};
            if (const auto* wt = w.try_get<scene::WorldTransform>(h.emitter))
                dir = math::transform_dir(wt->matrix, {0, 0, 1});
            paint->apply_paint(*target, h.position, h.normal, ink->color, ink->splatSize, stamp, dir, ink->heightRange);
        }
    };

    watch_shader(engine, paintShaders.bake, "assets/shaders/paint_bake.vert", "assets/shaders/paint_bake.frag");
    watch_compute_shader(engine, paintShaders.splat, "assets/shaders/paint_splat.comp");
    watch_compute_shader(engine, particleShaders.update, "assets/shaders/particle_update.comp");

}



void SplatGame::on_update(Engine& engine, double dt)
{
    poll_shaders(engine, dt);
    if (cachedGameState)
    {
        currentGameState->on_exit(*this, engine);
        currentGameState = std::move(cachedGameState);
        cachedGameState = nullptr;
        commandBuffer.clear();
        currentGameState->on_enter(*this, engine);
    }

    currentGameState->on_update(*this, engine, dt);

    commandBuffer.apply(engine.world());
}

void SplatGame::on_fixed_update(Engine& engine, double d)
{
    currentGameState->on_fixed_update(*this, engine, d);

    commandBuffer.apply(engine.world());
}

void SplatGame::load_new_state(std::unique_ptr<GameState> state)
{
    cachedGameState = std::move(state);
}

void SplatGame::on_render(Engine& engine, double alpha)
{
    var& win = engine.window();

    currentGameState->on_render(*this, engine, alpha);

}
