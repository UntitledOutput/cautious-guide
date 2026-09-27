#pragma once
#include "ecs/world.hpp"
#include "graphics/model.hpp"
#include "graphics/model_renderer.hpp"
#include "scene/transform.hpp"

namespace scene
{
    void render_models(ecs::World& world, const graphics::ModelCache& models, graphics::RenderMgr& r,
                       bool cull = false);
    ecs::Entity spawn_model(ecs::World& w, graphics::ModelHandle model, const scene::Transform& t = {});
}
