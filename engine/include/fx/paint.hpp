#pragma once

#include "core/ecs.hpp"
#include "graphics/model.hpp"
#include "graphics/render.hpp"
#include "physics/world.hpp"
#include <functional>

#include <array>
#include <vector>

namespace fx
{
    struct Splat
    {
        math::vec4 positionSize;
        math::vec4 normalFalloff;
        math::vec4 colorStrength; 
    };

    struct PaintSample
    {
        int team = -1; 
        float coverage = 0.0f;
        bool hit = false; 
    };

    
    struct PaintProbe
    {
        math::vec3 offset{}; 
        math::vec3 direction{0, -1, 0}; 
        float distance = 1.0f;
        u32 mask = ~0u;
        PaintSample result; 
    };

    struct PaintableObject
    {
        graphics::RenderTargetHandle bakeTarget = graphics::invalid_handle; 
        graphics::TextureHandle paintTexture = graphics::invalid_handle;
        graphics::TextureHandle displayTexture = graphics::invalid_handle; 
        std::vector<Splat> pending;
        std::shared_ptr<const graphics::CollisionGeometry> geometry; 
    };

    struct PaintShaders
    {
        graphics::ShaderHandle bake;
        graphics::ComputeShaderHandle splat;
        graphics::ComputeShaderHandle extend;
        graphics::ComputeShaderHandle query;
    };

    class PaintMgr
    {
    public:
        PaintMgr(graphics::RenderMgr& _renderer, const PaintShaders& _shaders);

        PaintableObject create_paintable(const graphics::ModelAsset& model);
        void apply_paint(PaintableObject& paintable, math::vec3 position, math::vec3 normal, int color, float size);
        int sample_paint(PaintableObject& paintable, math::vec3 position);
        void flush(ecs::World& world, const physics::PhysicsWorld& physics);

        int globalPaintTextureSize = 1024;
        float paintFalloff = 5.0f;
        float noiseAmount = 1.0f;
        float noiseScale = 15.0f;
        int extendRadius = 2;
        graphics::TextureHandle noiseTexture;

        std::array<math::vec4, 4> paintColors = {{
            {1, 0, 0, 1},
            {0, 1, 0, 1},
            {0, 0, 1, 1},
            {1, 1, 0, 1},
        }};

        
        std::function<PaintableObject*(ecs::Entity)> resolvePaintable;
        float coverageThreshold = 0.5f; 

    private:
        void flush_splats(ecs::World& world);
        void read_probe_results(ecs::World& world);
        void queue_probes(ecs::World& world, const physics::PhysicsWorld& physics);
        void ensure_buffer(graphics::BufferHandle& buffer, size_t bytes);

        graphics::BufferHandle queryBuffer = graphics::invalid_handle;
        graphics::BufferHandle resultBuffer = graphics::invalid_handle;
        std::vector<math::vec2> queryStaging;
        std::vector<ecs::Entity> queryOwners;
        u32 pendingResults = 0;
        graphics::RenderMgr& renderer;
        PaintShaders shaders;
        graphics::MaterialHandle bakeMaterial;
        graphics::BufferHandle splatBuffer = graphics::invalid_handle;
        std::vector<Splat> splatStaging;
    };
}
