#include "animation/animator.hpp"
#include "animation/pose.hpp"
#include "ecs/world.hpp"
#include "formats/bfres/bfres_file.hpp"
#include "formats/kcl.hpp"
#include "formats/sarc.hpp"
#include "game/game.hpp"
#include "game/map/map.hpp"
#include "game/map/map_scene.hpp"
#include "graphics/model.hpp"
#include "map_internal.hpp"
#include "formats/gx2.hpp"
#include "scene/hierarchy.hpp"
#include "scene/render_system.hpp"
#include "scene/transform.hpp"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <string>

graphics::TextureHandle load_env_texture(Engine& engine, const std::string& name, StageResources& resources)
{
    auto pack = static_cast<SarcArchive*>(engine.filesystem().read_file_auto("G:/Pack/Env.pack"));
    const SarcFile* cmn = pack->find("Env/Cmn.szs");
    if (!cmn)
        return graphics::invalid_handle;
    const SarcFile* genvb = cmn->get_archive()->find("Gambit.genvb");
    if (!genvb)
        return graphics::invalid_handle;
    const SarcFile* res = genvb->get_archive()->find("collect.genvres");
    if (!res)
        return graphics::invalid_handle;

    const BfresModel data = res->get_bfres()->parse();
    for (const auto& t : data.textures)
    {
        if (t.name != name || t.mips.empty())
            continue;
        const graphics::PixelFormat fmt = t.format == graphics::TextureFormat::R8     ? graphics::PixelFormat::R8
                                          : t.format == graphics::TextureFormat::RG8  ? graphics::PixelFormat::RG8
                                          : t.format == graphics::TextureFormat::RGB8 ? graphics::PixelFormat::RGB8
                                                                                      : graphics::PixelFormat::RGBA8;
        const graphics::TextureHandle h =
            engine.renderer().create_texture({int(t.width), int(t.height), t.mips[0], fmt, false});
        resources.textures.push_back(h);
        return h;
    }
    return graphics::invalid_handle;
}

void warm_env_resources(Engine& engine)
{
    auto pack = static_cast<SarcArchive*>(engine.filesystem().read_file_auto("G:/Pack/Env.pack"));
    const SarcFile* cmn = pack ? pack->find("Env/Cmn.szs") : nullptr;
    const SarcFile* genvb = cmn ? cmn->get_archive()->find("Gambit.genvb") : nullptr;
    if (const SarcFile* res = genvb ? genvb->get_archive()->find("collect.genvres") : nullptr)
        res->get_bfres();
}

static std::vector<byte> rotate_face(const std::vector<byte>& src)
{
    std::vector<byte> out(src.size());
    const size_t n = src.size() / 4;
    for (size_t i = 0; i < n; ++i)
        std::memcpy(&out[(n - 1 - i) * 4], &src[i * 4], 4);
    return out;
}

bool load_snapshot_cubemaps(Engine& engine, StageResources& resources)
{
    auto pack = static_cast<SarcArchive*>(engine.filesystem().read_file_auto("G:/Pack/Env.pack"));
    const SarcFile* cmn = pack ? pack->find("Env/Cmn.szs") : nullptr;
    const SarcFile* genvb = cmn ? cmn->get_archive()->find("Gambit.genvb") : nullptr;
    const SarcFile* res = genvb ? genvb->get_archive()->find("collect.genvres") : nullptr;
    if (!res)
        return false;

    for (const auto& t : res->get_bfres()->textures)
    {
        if (t.name != "snapshotcubemap" || t.depth < 6)
            continue;
        const gx2::Surface s{t.width, t.height, u32(t.format), u32(t.tileMode), t.swizzle, t.pitch};
        const auto levels = gx2::decode_array_rgba8(s, t.depth, t.mipmapCount, t.data, t.mipData, t.mipOffsets);

        auto& r = engine.renderer();
        const auto upload = [&](u32 first)
        {
            static constexpr u32 order[6] = {0, 1, 2, 3, 5, 4};
            static constexpr bool flip[6] = {true, true, false, false, true, true};
            std::vector<std::vector<byte>> faces;
            for (const auto& level : levels)
                for (u32 f = 0; f < 6; ++f)
                {
                    const auto& src = level[first + order[f]];
                    faces.push_back(flip[f] ? rotate_face(src) : src);
                }
            const graphics::TextureHandle cube = r.create_cubemap(int(t.width), faces);
            resources.textures.push_back(cube);
            return cube;
        };
        r.set_global_texture("envCube", upload(0));
        if (t.depth >= 12)
            r.set_global_texture("envCubeInk", upload(6));
        return true;
    }
    return false;
}

void update_scene_fx(Engine& engine, math::vec3 focus)
{
    auto& r = engine.renderer();
    engine.world().view<SceneFx>().each(
        [&](ecs::Entity, SceneFx& fx)
        {
            const double now =
                std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
            if (fx.startTime < 0.0)
                fx.startTime = now;
            const float seconds = float(now - fx.startTime);

            graphics::SceneLighting l = r.scene_lighting();
            l.cloudScroll.x = std::fmod(fx.cloudVelocity.x * seconds, 1.0f);
            l.cloudScroll.y = std::fmod(fx.cloudVelocity.y * seconds, 1.0f);
            for (size_t i = 0; i < 2; ++i)
            {
                const MapLighting::Projection& p = fx.projections[i];
                if (!p.enabled)
                {
                    l.projShadowBright[i] = {1.0f, 1.0f, 1.0f, 0.0f};
                    continue;
                }
                const math::mat4 view = math::look_at(p.viewPos, p.viewAt, p.viewUp);
                const float halfH = p.height * 0.5f;
                const math::mat4 proj =
                    p.type == 1 ? math::ortho(-halfH * p.aspect, halfH * p.aspect, -halfH, halfH, p.zNear, p.zFar)
                                : math::perspective(math::radians(p.fovy), p.aspect, p.zNear, p.zFar);
                l.projShadowMtx[i] = proj * view;

                constexpr float tau = 6.2831853f;
                math::vec2 t{p.trans.x + p.velocity.x * seconds, p.trans.y + p.velocity.y * seconds};
                if (p.swingCycX > 0)
                    t.x += p.swingAmp.x * std::sin(tau * seconds * 60.0f / float(p.swingCycX));
                if (p.swingCycY > 0)
                    t.y += p.swingAmp.y * std::sin(tau * seconds * 60.0f / float(p.swingCycY));
                t.x = std::fmod(t.x, 1.0f);
                t.y = std::fmod(t.y, 1.0f);
                const float a = math::radians(p.rotate + p.rotSpeed * seconds);
                const float c = std::cos(a), s = std::sin(a);
                const float m00 = c * p.scale.x, m01 = -s * p.scale.y;
                const float m10 = s * p.scale.x, m11 = c * p.scale.y;
                const float ox = 0.5f + t.x - (m00 + m01) * 0.5f;
                const float oy = 0.5f + t.y - (m10 + m11) * 0.5f;
                l.projShadowUvA[i] = {m00, m01, ox, p.density};
                l.projShadowUvB[i] = {m10, m11, oy, p.repeat ? 1.0f : 0.0f};
                l.projShadowBright[i] = {p.bright.x, p.bright.y, p.bright.z, 1.0f};
            }
            l.blobShadow = {focus.x, focus.y, focus.z, l.blobShadow.w};
            r.set_scene_lighting(l);
        });
}

void update_sun_shadows(Engine& engine, math::vec3 focus)
{
    auto& r = engine.renderer();
    engine.world().view<SunShadow>().each(
        [&](ecs::Entity, SunShadow& s)
        {
            if (s.target == graphics::invalid_handle)
            {
                s.target = r.create_render_target({s.size, s.size, {}, graphics::PixelFormat::Depth32F});
                r.set_global_texture("shadowMap", r.render_target_depth(s.target));
            }

            graphics::SceneLighting light = r.scene_lighting();
            const math::vec4 dir = light.shadowLightDir.w > 0.0f ? light.shadowLightDir : light.sunDirection;
            const math::vec3 toSun = math::normalize(math::vec3{dir.x, dir.y, dir.z});
            const math::vec3 up = std::abs(toSun.y) > 0.99f ? math::vec3{0, 0, 1} : math::vec3{0, 1, 0};

            const math::mat4 view = math::look_at(toSun, math::vec3{0, 0, 0}, up);
            const math::vec3 lp = math::transform_point(view, focus);
            const float texel = 2.0f * s.extent / float(s.size);
            const float cx = std::round(lp.x / texel) * texel;
            const float cy = std::round(lp.y / texel) * texel;
            const float half = s.depthRange * 0.5f;

            graphics::CameraData cam{};
            cam.view = view;
            cam.projection =
                math::ortho(cx - s.extent, cx + s.extent, cy - s.extent, cy + s.extent, -lp.z - half, -lp.z + half);
            cam.viewProjection = cam.projection * cam.view;
            const math::vec3 eye = focus + toSun * half;
            cam.position = {eye.x, eye.y, eye.z, 1.0f};

            r.render_shadow_map(s.target, cam, [&] { scene::render_models(engine.world(), engine.models(), r); });

            light.shadowViewProj = cam.viewProjection;
            light.shadowParams = {1.0f, s.bias, 1.0f / float(s.size), s.strength};
            r.set_scene_lighting(light);
        });
}

void capture_env_probes(Engine& engine)
{
    auto& r = engine.renderer();
    bool linearEnv = false, linearInk = false;
    engine.world().view<EnvProbe>().each(
        [&](ecs::Entity, EnvProbe& p)
        {
            if (!p.captured)
            {
                r.capture_cubemap(p.cube, p.position, p.zNear, p.zFar,
                                  [&] { scene::render_models(engine.world(), engine.models(), r); });
                r.set_global_texture(p.sampler, p.cube);
                p.captured = true;
            }
            (p.sampler == "envCubeInk" ? linearInk : linearEnv) = true;
        });

    graphics::SceneLighting l = r.scene_lighting();
    const float x = linearEnv ? 0.0f : 1.0f;
    const float y = linearInk ? 0.0f : 1.0f;
    if (l.envParams.x != x || l.envParams.y != y)
    {
        l.envParams.x = x;
        l.envParams.y = y;
        r.set_scene_lighting(l);
    }
}