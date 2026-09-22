#pragma once

#include "ecs/world.hpp"
#include "graphics/model.hpp"
#include "graphics/render.hpp"
#include "physics/world.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace fx
{
    struct Splat
    {
        math::vec4 positionSize;
        math::vec4 normalFalloff;
        math::vec4 colorStrength;
        math::vec4 stamp;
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

    struct PaintTile
    {
        math::vec3 min{1.0f, 1.0f, 1.0f};
        math::vec3 max{-1.0f, -1.0f, -1.0f};
    };

    struct PaintableObject
    {
        graphics::RenderTargetHandle bakeTarget = graphics::invalid_handle;
        graphics::TextureHandle paintTexture = graphics::invalid_handle;
        graphics::TextureHandle displayTexture = graphics::invalid_handle;
        std::vector<Splat> pending;
        std::vector<Splat> pendingLocal;
        bool clearing = false;
        std::shared_ptr<const graphics::CollisionGeometry> geometry;
        std::shared_ptr<const std::vector<PaintTile>> tiles;
        int size = 0;
        u32 revision = 0;
    };

    void release_paintable(graphics::RenderMgr& renderer, PaintableObject& paintable);

    struct PaintCoverage
    {
        std::array<std::uint64_t, 4> teams{0, 0, 0, 0};
        std::uint64_t paintable = 0;

        float share(int team) const { return paintable ? float(teams[size_t(team)]) / float(paintable) : 0.0f; }
    };

    struct PaintShaders
    {
        graphics::ShaderHandle bake;
        graphics::ComputeShaderHandle splat;
        graphics::ComputeShaderHandle extend;
        graphics::ComputeShaderHandle query;
        graphics::ComputeShaderHandle count = graphics::invalid_handle;
        graphics::ComputeShaderHandle clear = graphics::invalid_handle;
    };

    class PaintMgr
    {
    public:
        PaintMgr(graphics::RenderMgr& _renderer, const PaintShaders& _shaders);

        PaintableObject create_paintable(const graphics::ModelAsset& model, int textureSize = 0);

        void set_stamps(std::span<const graphics::TextureData> stamps);
        int stamp_index(std::string_view name) const;
        void apply_paint(PaintableObject& paintable, math::vec3 position, math::vec3 normal, int color, float size,
                         int stamp = -1, math::vec3 direction = {}, float heightRange = 0.0f);
        void clear_paint(PaintableObject& paintable);

        graphics::TextureHandle stampAtlas = graphics::invalid_handle;
        int stampCellSize = 64;
        int stampColumns = 8;
        float floorCos = 0.7071f;
        float wallCos = 0.0872f;
        float stampScale = 10.0f;
        float overwriteRate = 3.0f;
        int sample_paint(PaintableObject& paintable, math::vec3 position);
        struct CoverageTarget
        {
            const PaintableObject* paintable = nullptr;
            math::mat4 model = math::mat4::identity();
        };

        bool request_coverage(std::span<const CoverageTarget> targets);
        std::optional<PaintCoverage> take_coverage();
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
        std::function<void(ecs::Entity, std::span<const Splat>)> onSplats;
        bool acceptPaint = true;
        float coverageThreshold = 0.5f;
        float layerHeight = 0.0f;
        float paintMinY = -1e30f;
        float paintMaxY = 1e30f;

    private:
        void flush_splats(ecs::World& world);
        void read_probe_results(ecs::World& world);
        void queue_probes(ecs::World& world, const physics::PhysicsWorld& physics);
        void ensure_buffer(graphics::BufferHandle& buffer, size_t bytes,
                           graphics::BufferUsage usage = graphics::BufferUsage::Storage);

        struct ProbeSlot
        {
            graphics::BufferHandle queryBuffer = graphics::invalid_handle;
            graphics::BufferHandle resultBuffer = graphics::invalid_handle;
            std::vector<ecs::Entity> owners;
            u32 count = 0;
            std::uint64_t serial = 0;
        };

        void consume_probe_slot(ecs::World& world, ProbeSlot& slot);

        std::array<ProbeSlot, 3> probeSlots;
        graphics::BufferHandle coverageBuffer = graphics::invalid_handle;
        std::uint64_t coverageSerial = 0;
        bool coveragePending = false;
        std::vector<u32> tileStaging;
        graphics::BufferHandle tileBuffer = graphics::invalid_handle;
        u32 nextProbeSlot = 0;
        std::vector<math::vec2> queryStaging;
        graphics::RenderMgr& renderer;
        PaintShaders shaders;
        graphics::MaterialHandle bakeMaterial;
        graphics::BufferHandle splatBuffer = graphics::invalid_handle;
        std::vector<Splat> splatStaging;

        std::vector<float> stampAspects;
        std::unordered_map<std::string, int> stampNames;
    };
}
