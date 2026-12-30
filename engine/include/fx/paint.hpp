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

    struct PaintMark
    {
        math::vec3 position{};
        math::vec3 normal{0, 1, 0};
        math::vec3 heading{};
        int color = 0;
        int stamp = -1;
        float halfWidth = 1.0f;
        float halfLength = 0.0f;
        float depth = 0.0f;
        int tally = -1;
        int coats = 1;
    };

    enum class PaintFaces
    {
        ByAngle,
        Floor,
        Wall,
        Ignored
    };

    struct PaintPatch
    {
        const graphics::MeshData* mesh = nullptr;
        PaintFaces faces = PaintFaces::Ignored;
        bool rim = false;
    };

    struct PaintSample
    {
        int team = -1;
        float coverage = 0.0f;
        bool hit = false;
    };

    struct PaintShares
    {
        std::array<float, 2> teams{0.0f, 0.0f};
        bool measured = false;
    };

    PaintShares paint_shares(float first, float second, float all, float whole);
    std::array<float, 3> join_areas(std::array<float, 3> middle, std::array<float, 3> beside, float circle);

    struct PaintProbe
    {
        math::vec3 offset{};
        math::vec3 direction{0, -1, 0};
        float distance = 1.0f;
        u32 mask = ~0u;
        PaintSample result;
        float radius = 0.0f;
        float height = 1.0f;
        PaintShares around;
    };

    struct PaintAngles
    {
        float floorCos = 0.0872f;
        float ceilingCos = -0.0872f;
        float wallTurnCos = 0.7f;
    };

    struct PaintTile
    {
        math::vec3 min{1.0f, 1.0f, 1.0f};
        math::vec3 max{-1.0f, -1.0f, -1.0f};
    };

    constexpr int paint_block_texels = 8;

    struct PaintBlock
    {
        u32 place = 0;
        PaintTile bounds;
    };

    std::vector<PaintBlock> paint_blocks(const graphics::CollisionGeometry& geometry, int size);

    class PaintBlockTree
    {
    public:
        explicit PaintBlockTree(std::span<const PaintBlock> blocks);

        void find(math::vec3 center, math::vec3 half, std::vector<u32>& found) const;

    private:
        void visit(size_t level, size_t index, math::vec3 center, math::vec3 half, std::vector<u32>& found) const;

        std::vector<u32> places;
        std::vector<std::vector<PaintTile>> levels;
    };

    struct PaintableObject
    {
        graphics::RenderTargetHandle bakeTarget = graphics::invalid_handle;
        graphics::TextureHandle paintTexture = graphics::invalid_handle;
        graphics::TextureHandle displayTexture = graphics::invalid_handle;
        graphics::TextureHandle nearestTexture = graphics::invalid_handle; // where the gaps copy their ink from
        std::vector<Splat> pending;
        std::vector<Splat> pendingLocal;
        std::vector<Splat> presses;
        bool clearing = false;
        bool nearestReady = false;
        bool tallied = true;
        std::vector<graphics::MeshHandle> patches;
        std::shared_ptr<const graphics::CollisionGeometry> geometry;
        std::shared_ptr<const std::vector<PaintBlock>> tiles;
        std::shared_ptr<const PaintBlockTree> blocks;
        int size = 0;
        u32 revision = 0;
    };

    void release_paintable(graphics::RenderMgr& renderer, PaintableObject& paintable);

    struct PaintCoverage
    {
        std::array<std::uint64_t, 2> teams{0, 0};
        std::uint64_t paintable = 0;

        float share(int team) const { return paintable ? float(teams[size_t(team)]) / float(paintable) : 0.0f; }
    };

    struct PaintShaders
    {
        graphics::ShaderHandle bake;
        graphics::ComputeShaderHandle splat;
        graphics::ComputeShaderHandle nearest;
        graphics::ComputeShaderHandle extend;
        graphics::ComputeShaderHandle query;
        graphics::ComputeShaderHandle count = graphics::invalid_handle;
        graphics::ComputeShaderHandle clear = graphics::invalid_handle;
        graphics::ComputeShaderHandle area = graphics::invalid_handle;
    };

    class PaintMgr
    {
    public:
        static constexpr float coverage_area_scale = 64.0f;

        PaintMgr(graphics::RenderMgr& _renderer, const PaintShaders& _shaders);

        PaintableObject create_paintable(const graphics::ModelAsset& model, int textureSize = 0,
                                         const std::function<PaintFaces(u32 materialSlot)>& faces = {},
                                         std::span<const PaintPatch> patches = {});

        void set_stamps(std::span<const graphics::TextureData> stamps);
        int stamp_index(std::string_view name) const;
        void apply_paint(PaintableObject& paintable, const PaintMark& mark);
        void press_paint(PaintableObject& paintable, const PaintMark& mark);
        void clear_paint(PaintableObject& paintable);

        graphics::TextureHandle stampAtlas = graphics::invalid_handle;
        int stampCellSize = 64;
        int stampColumns = 8;
        PaintAngles angles;
        int sample_paint(PaintableObject& paintable, math::vec3 position);
        struct CoverageTarget
        {
            const PaintableObject* paintable = nullptr;
            math::mat4 model = math::mat4::identity();
        };

        bool request_coverage(std::span<const CoverageTarget> targets);
        std::optional<PaintCoverage> take_coverage();
        bool measures_gains() const { return shaders.count != graphics::invalid_handle; }
        void forget_gains();
        void flush(ecs::World& world, const physics::PhysicsWorld& physics);

        int globalPaintTextureSize = 1024;
        float paintFalloff = 5.0f;
        int extendRadius = 2;

        std::array<math::vec4, 4> paintColors = {{
            {1, 0, 0, 1},
            {0, 1, 0, 1},
            {0, 0, 1, 1},
            {1, 1, 0, 1},
        }};

        std::function<PaintableObject*(ecs::Entity)> resolvePaintable;
        std::function<void(ecs::Entity, std::span<const Splat>)> onSplats;
        std::function<void(int tally, float area)> onGain;
        bool acceptPaint = true;
        float countFloorCos = 0.5f;
        bool countFromAbove = false;
        float coverageThreshold = 0.5f;
        float pressMargin = 0.3f;
        float layerHeight = 0.0f;
        float paintMinY = -1e30f;
        float paintMaxY = 1e30f;

    private:
        bool takes_mark(const PaintMark& mark) const;
        Splat make_splat(const PaintMark& mark, float strength, float tally) const;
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

        struct Circle
        {
            math::vec4 centerRadius;
            math::vec4 normalHeight;
        };

        struct AreaQuery
        {
            const PaintableObject* paintable;
            Circle circle;
            ecs::Entity owner;
            bool beside = false;
        };

        struct AreaOwner
        {
            ecs::Entity entity;
            bool beside = false;
        };

        struct AreaSlot
        {
            graphics::BufferHandle circleBuffer = graphics::invalid_handle;
            graphics::BufferHandle jobBuffer = graphics::invalid_handle;
            graphics::BufferHandle areaBuffer = graphics::invalid_handle;
            std::vector<AreaOwner> owners;
            std::uint64_t serial = 0;
        };

        struct GainSlot
        {
            graphics::BufferHandle buffer = graphics::invalid_handle;
            u32 count = 0;
            std::uint64_t serial = 0;
        };

        void queue_areas(std::vector<AreaQuery>& queries);
        void queue_beside(ecs::World& world, const physics::PhysicsWorld& physics, const PaintProbe& probe,
                          ecs::Entity owner, const physics::CastHit& middle, std::vector<AreaQuery>& areas) const;
        void read_areas(ecs::World& world);
        void read_gains();
        GainSlot& free_gain_slot(u32 count);
        void upload(graphics::BufferHandle& buffer, std::span<const byte> bytes,
                    graphics::BufferUsage usage = graphics::BufferUsage::Storage);

        std::array<AreaSlot, 3> areaSlots;
        u32 nextAreaSlot = 0;
        std::vector<GainSlot> gainSlots;
        graphics::BufferHandle noGains = graphics::invalid_handle;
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
        std::array<std::array<graphics::MaterialHandle, 4>, 2> bakeMaterials;
        graphics::BufferHandle splatBuffer = graphics::invalid_handle;
        std::vector<Splat> splatStaging;

        std::unordered_map<std::string, int> stampNames;
    };
}
