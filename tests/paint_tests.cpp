#include "../engine/src/graphics/shader_library.hpp"
#include "fx/paint.hpp"
#include "graphics/rhi/rhi_device.hpp"
#include "math/math.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <shaderc/shader_program.hpp>
#include <span>
#include <string>
#include <vector>

using namespace graphics;

namespace
{
    constexpr int side = 16;
    constexpr float area_scale = 1024.0f, threshold = 0.3f;

    std::unique_ptr<rhi::Device> gpu()
    {
        if (!rhi::Device::available(rhi::Backend::Metal))
            return nullptr;
        rhi::DeviceDesc d;
        d.backend = rhi::Backend::Metal;
        d.headless = true;
        if (const char* gpu = std::getenv("ENGINE_TEST_GPU"))
            d.gpuPreference = std::atoi(gpu);
        return rhi::Device::create(d);
    }

    template <typename T>
    std::span<const byte> bytes_of(const std::vector<T>& values)
    {
        return {reinterpret_cast<const byte*>(values.data()), values.size() * sizeof(T)};
    }

    struct Pass
    {
        rhi::Device& dev;
        rhi::ShaderReflection reflection;
        rhi::ShaderId shader;
        rhi::ComputePipelineId pipeline;
        std::vector<byte> params;

        Pass(rhi::Device& _dev, const std::string& name)
            : dev(_dev)
        {
            shaderc::Program program;
            std::string error;
            REQUIRE_MESSAGE(shaderc::read_program(ENGINE_TEST_SHADER_DIR, name, program, &error), error);
            reflection = shader_reflection(program, dev.backend());
            rhi::ShaderReflection ignored = reflection;
            shader = dev.create_shader(shader_desc(program, dev.backend()), ignored);
            pipeline = dev.create_pipeline(rhi::ComputePipelineDesc{shader});
            params.resize(binding("Params").size);
        }

        ~Pass()
        {
            dev.destroy(pipeline);
            dev.destroy(shader);
        }

        const rhi::ShaderBinding& binding(const std::string& name) const
        {
            const auto it = std::find_if(reflection.bindings.begin(), reflection.bindings.end(),
                                         [&](const rhi::ShaderBinding& b) { return b.name == name; });
            REQUIRE_MESSAGE(it != reflection.bindings.end(), name);
            return *it;
        }

        template <typename T>
        void set(const std::string& name, const T& value)
        {
            for (const auto& member : binding("Params").members)
                if (member.name == name)
                {
                    std::memcpy(params.data() + member.offset, &value, sizeof(T));
                    return;
                }
            FAIL("no param " << name);
        }

        void run(const std::vector<std::pair<std::string, std::pair<rhi::BufferId, size_t>>>& buffers,
                 const std::vector<std::pair<std::string, rhi::TextureId>>& images, u32 groups,
                 u32 groupsDown = 0)
        {
            rhi::CommandBuffer& cmd = dev.commands();
            cmd.begin_compute_pass("paint");
            const auto uniform = dev.allocate_transient(params.size(), rhi::BufferUsage::Uniform);
            std::memcpy(uniform.cpu, params.data(), params.size());
            cmd.set_compute_pipeline(pipeline);
            cmd.bind_uniform_buffer(binding("Params").slot, uniform.buffer, uniform.offset, params.size());
            for (const auto& [name, buffer] : buffers)
                cmd.bind_storage_buffer(binding(name).slot, buffer.first, 0, buffer.second);
            for (const auto& [name, image] : images)
                cmd.bind_storage_image(binding(name).slot, image, Access::ReadWrite);
            cmd.dispatch(groups, groupsDown ? groupsDown : groups, 1);
            cmd.end_compute_pass();
        }
    };

    struct Surface
    {
        rhi::Device& dev;
        rhi::TextureId position, normal, paint, stamps;
        std::vector<std::pair<rhi::BufferId, size_t>> buffers;

        rhi::TextureId texture(PixelFormat format, std::span<const byte> pixels)
        {
            rhi::TextureDesc d;
            d.format = format;
            d.width = d.height = side;
            d.usage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst |
                      rhi::TextureUsage::TransferSrc;
            const rhi::TextureId t = dev.create_texture(d);
            dev.upload_texture(t, 0, 0, pixels);
            return t;
        }

        static std::uint16_t half(float v)
        {
            if (std::fabs(v) < 1e-4f)
                return 0;
            u32 bits;
            std::memcpy(&bits, &v, 4);
            return std::uint16_t(((bits >> 16) & 0x8000) | ((((bits >> 23) & 0xFF) - 112) << 10) |
                                 ((bits >> 13) & 0x3FF));
        }

        Surface(rhi::Device& _dev, float lean, float kind)
            : dev(_dev)
        {
            const float up = std::cos(math::radians(lean)), out = std::sin(math::radians(lean));
            std::vector<float> at;
            std::vector<std::uint16_t> facing;
            for (int y = 0; y < side; ++y)
                for (int x = 0; x < side; ++x)
                {
                    const float down = float(y) - 7.5f;
                    at.insert(at.end(), {float(x) - 7.5f, -down * out, down * up, 1.0f});
                    facing.insert(facing.end(), {half(0.0f), half(up), half(out), half(kind)});
                }
            position = texture(PixelFormat::RGBA32F, bytes_of(at));
            normal = texture(PixelFormat::RGBA16F, bytes_of(facing));
            paint = texture(PixelFormat::R32Uint, bytes_of(std::vector<u32>(size_t(side * side), 0)));
            set_stamp(1.0f, 1.0f);
            normalUp = {0.0f, up, out};
        }

        void set_stamp(float height, float strength)
        {
            if (stamps)
                dev.destroy(stamps);
            const u32 texel = u32(height * 255.0f + 0.5f) | u32(strength * 255.0f + 0.5f) << 24;
            stamps = texture(PixelFormat::RGBA8, bytes_of(std::vector<u32>(size_t(side * side), texel)));
        }

        void fill(float first, float second)
        {
            const u32 texel = u32(first * 65535.0f + 0.5f) | u32(second * 65535.0f + 0.5f) << 16;
            dev.upload_texture(paint, 0, 0, bytes_of(std::vector<u32>(size_t(side * side), texel)));
        }

        std::array<float, 2> thickness(int x, int y)
        {
            std::vector<u32> texels(size_t(side * side));
            dev.read_texture(paint, 0, 0, {reinterpret_cast<byte*>(texels.data()), texels.size() * sizeof(u32)});
            const u32 texel = texels[size_t(y * side + x)];
            return {float(texel & 0xFFFF) / 65535.0f, float(texel >> 16) / 65535.0f};
        }

        fx::Splat press(int team, float radius, int tally = -1) const
        {
            fx::Splat s = mark(team, 0.0f, radius, tally);
            s.colorStrength.y = -1.0f;
            s.colorStrength.w = 20.0f;
            s.stamp = {0.0f, 0.0f, radius, 0.0f};
            return s;
        }

        fx::Splat coated(int team, float radius, float coats, int tally) const
        {
            fx::Splat s = press(team, radius, tally);
            s.colorStrength.y = coats;
            return s;
        }

        ~Surface()
        {
            for (const rhi::TextureId t : {position, normal, paint, stamps})
                dev.destroy(t);
            for (const auto& b : buffers)
                dev.destroy(b.first);
        }

        template <typename T>
        std::pair<rhi::BufferId, size_t> buffer(const std::vector<T>& values)
        {
            const size_t size = values.size() * sizeof(T);
            buffers.push_back({dev.create_buffer({size, rhi::BufferUsage::Storage | rhi::BufferUsage::TransferDst |
                                                            rhi::BufferUsage::TransferSrc},
                                                 bytes_of(values)),
                               size});
            return buffers.back();
        }

        std::vector<float> read(std::pair<rhi::BufferId, size_t> from, float scale)
        {
            std::vector<u32> values(from.second / sizeof(u32));
            dev.read_buffer(from.first, 0, {reinterpret_cast<byte*>(values.data()), from.second});
            std::vector<float> out;
            for (const u32 v : values)
                out.push_back(float(v) / scale);
            return out;
        }

        fx::Splat mark(int team, float x, float radius, int tally) const
        {
            return {{x, 0.0f, 0.0f, radius},
                    {normalUp.x, normalUp.y, normalUp.z, 1.0f},
                    {float(team), 1.0f, float(tally + 1), 0.0f},
                    {0.0f, 0.0f, 0.0f, -1.0f}};
        }

        std::vector<float> splat(const std::vector<fx::Splat>& marks, bool fromAbove = true,
                                 float floorCos = fx::PaintAngles{}.floorCos)
        {
            Pass pass(dev, "paint_splat");
            pass.set("splatCount", u32(marks.size()));
            pass.set("floorCos", floorCos);
            pass.set("ceilingCos", -floorCos);
            pass.set("wallTurnCos", fx::PaintAngles{}.wallTurnCos);
            pass.set("stampCellSize", 16);
            pass.set("stampColumns", 1);
            pass.set("threshold", threshold);
            pass.set("pressLeast", threshold + 0.3f);
            pass.set("tallyCount", 3u);
            pass.set("minY", -100.0f);
            pass.set("maxY", 100.0f);
            pass.set("countFloorCos", 0.0872f);
            pass.set("fromAbove", u32(fromAbove));
            pass.set("areaScale", area_scale);
            pass.set("model", math::mat4::identity());
            const auto gains = buffer(std::vector<u32>(3, 0));
            pass.run({{"Splats", buffer(marks)}, {"Tiles", buffer(std::vector<u32>(4, 0))}, {"Gains", gains}},
                     {{"paintTex", paint}, {"positionTex", position}, {"normalTex", normal}, {"stampTex", stamps}},
                     side / 8);
            return read(gains, area_scale);
        }

        std::vector<float> count()
        {
            Pass pass(dev, "paint_count");
            pass.set("minY", -100.0f);
            pass.set("maxY", 100.0f);
            pass.set("floorCos", 0.0872f);
            pass.set("areaScale", area_scale);
            pass.set("threshold", threshold);
            pass.set("fromAbove", 1u);
            pass.set("model", math::mat4::identity());
            const auto counts = buffer(std::vector<u32>(3, 0));
            pass.run({{"Coverage", counts}},
                     {{"paintTex", paint}, {"positionTex", position}, {"normalTex", normal}}, side / 8);
            return read(counts, area_scale);
        }

        fx::PaintShares around(float x, float radius)
        {
            Pass pass(dev, "paint_area");
            pass.set("areaScale", area_scale * 64.0f);
            pass.set("threshold", threshold);
            const std::vector<math::vec4> circles{{x, 0.0f, 0.0f, radius},
                                                  {normalUp.x, normalUp.y, normalUp.z, 10.0f}};
            const auto areas = buffer(std::vector<u32>(3, 0));
            const std::vector<std::array<u32, 2>> blocks{{0, 0}, {1, 0}, {1 << 16, 0}, {1 | 1 << 16, 0}};
            pass.run({{"Circles", buffer(circles)}, {"Jobs", buffer(blocks)}, {"Areas", areas}},
                     {{"paintTex", paint}, {"positionTex", position}, {"normalTex", normal}}, u32(blocks.size()), 1);
            const std::vector<float> found = read(areas, area_scale * 64.0f);
            return fx::paint_shares(found[0], found[1], found[2], math::radians(180.0f));
        }

        math::vec3 normalUp;
    };
}

TEST_CASE("paint: a second model fills only what the first leaves of the circle")
{
    const auto half = fx::join_areas({50, 0, 50}, {50, 0, 50}, 100);
    CHECK(half[0] == doctest::Approx(100.0f));
    CHECK(half[2] == doctest::Approx(100.0f));

    const auto below = fx::join_areas({100, 0, 100}, {0, 80, 80}, 100);
    CHECK(below[0] == doctest::Approx(100.0f));
    CHECK(below[1] == doctest::Approx(0.0f));

    const auto lapping = fx::join_areas({60, 0, 60}, {0, 80, 80}, 100);
    CHECK(lapping[1] == doctest::Approx(40.0f));
    CHECK(lapping[2] == doctest::Approx(100.0f));

    CHECK(fx::join_areas({30, 10, 60}, {0, 0, 0}, 100)[2] == doctest::Approx(60.0f));
}

TEST_CASE("paint: shares never count less ground than the circle")
{
    CHECK_FALSE(fx::paint_shares(0, 0, 0, 10).measured);
    CHECK(fx::paint_shares(5, 0, 5, 10).teams[0] == doctest::Approx(0.5f));
    CHECK(fx::paint_shares(5, 10, 20, 10).teams[0] == doctest::Approx(0.25f));
    CHECK(fx::paint_shares(5, 10, 20, 10).teams[1] == doctest::Approx(0.5f));
}

TEST_CASE("paint: every spot lies inside the bounds of its block, and the bounds stay tight")
{
    constexpr int size = 256;
    graphics::CollisionGeometry geo;
    geo.positions = {{0, 0, 0}, {400, 0, 0}, {0, 80, 400}, {-50, 7, 3}, {-40, 9, 3}, {-50, 7, 20}};
    geo.uv1 = {{0.05f, 0.05f}, {0.9f, 0.1f}, {0.1f, 0.85f}, {0.9f, 0.9f}, {0.93f, 0.9f}, {0.9f, 0.96f}};
    geo.indices = {0, 1, 2, 3, 4, 5};
    const auto blocks = fx::paint_blocks(geo, size);
    constexpr int across = size / fx::paint_block_texels, steps = 60;
    REQUIRE(blocks.size() <= size_t(across * across));
    int outside = 0;
    for (u32 t = 0; t < 6; t += 3)
        for (int i = 0; i <= steps; ++i)
            for (int j = 0; i + j <= steps; ++j)
            {
                const float u = float(i) / steps, v = float(j) / steps, w = 1.0f - u - v;
                const math::vec2 uv = geo.uv1[t] * w + geo.uv1[t + 1] * u + geo.uv1[t + 2] * v;
                const math::vec3 p = geo.positions[t] * w + geo.positions[t + 1] * u + geo.positions[t + 2] * v;
                const int x = int(uv.x * size) / fx::paint_block_texels, y = int(uv.y * size) / fx::paint_block_texels;
                outside += std::none_of(blocks.begin(), blocks.end(),
                                        [&](const fx::PaintBlock& b)
                                        {
                                            const auto& [min, max] = b.bounds;
                                            return b.place == (u32(x) | u32(y) << 16) && p.x >= min.x && p.y >= min.y &&
                                                   p.z >= min.z && p.x <= max.x && p.y <= max.y && p.z <= max.z;
                                        });
            }
    CHECK(outside == 0);
    float widest = 0.0f;
    for (const fx::PaintBlock& block : blocks)
        widest = std::max(widest, block.bounds.max.x - block.bounds.min.x);
    CHECK(widest < 30.0f);
}

TEST_CASE("paint: the block tree finds every block that touches a box")
{
    constexpr u32 across = 40;
    std::vector<fx::PaintBlock> blocks;
    for (u32 i = 0; i < across * across; ++i)
        if (i % 5 != 0)
        {
            const float x = float(i % across) * 3.0f, z = float(i / across) * 3.0f, y = float(i * 7 % 11);
            const u32 place = i % across | i / across << 16;
            blocks.push_back({place, {{x, y, z}, {x + 3.0f, y + 0.5f, z + 3.0f}}});
            if (i % 3 == 0)
                blocks.push_back({place, {{z, y, x}, {z + 1.0f, y + 2.0f, x + 1.0f}}});
        }
    const fx::PaintBlockTree tree(blocks);
    for (int k = 0; k < 60; ++k)
    {
        const math::vec3 p{float(k * 13 % 130) - 5.0f, float(k % 12), float(k * 29 % 130) - 5.0f};
        const math::vec3 half{0.5f + float(k % 9) * 2.0f, 1.0f + float(k % 4), 0.5f + float(k % 7)};
        std::vector<u32> found, expected;
        tree.find(p, half, found);
        for (const auto& [place, b] : blocks)
        {
            const math::vec3 lo = p - half, hi = p + half;
            if (b.min.x <= hi.x && b.max.x >= lo.x && b.min.y <= hi.y && b.max.y >= lo.y && b.min.z <= hi.z &&
                b.max.z >= lo.z)
                expected.push_back(place);
        }
        std::sort(expected.begin(), expected.end());
        expected.erase(std::unique(expected.begin(), expected.end()), expected.end());
        CHECK(found == expected);
    }
    std::vector<u32> none;
    fx::PaintBlockTree(std::span<const fx::PaintBlock>{}).find({0, 0, 0}, {9, 9, 9}, none);
    CHECK(none.empty());
}

TEST_CASE("paint: gains are the floor that changed hands")
{
    auto dev = gpu();
    if (!dev)
        return;
    Surface floor(*dev, 0.0f, 1.0f);
    const auto first = floor.splat({floor.mark(0, 0.0f, 4.0f, 0)});
    CHECK(first[0] == doctest::Approx(math::radians(180.0f) * 16.0f).epsilon(0.1));
    CHECK(first[1] == 0.0f);
    CHECK(floor.splat({floor.mark(0, 0.0f, 4.0f, 0)})[0] == 0.0f);
    CHECK(floor.splat({floor.mark(1, 0.0f, 4.0f, 2)})[2] == doctest::Approx(first[0]));
    CHECK(floor.splat({floor.mark(0, 0.0f, 4.0f, -1)}) == std::vector<float>(3, 0.0f));
    const auto counted = floor.count();
    CHECK(counted[0] == doctest::Approx(first[0]));
    CHECK(counted[1] == 0.0f);
    CHECK(counted[2] == doctest::Approx(256.0f));
}

TEST_CASE("paint: marks in one frame each get their own part")
{
    auto dev = gpu();
    if (!dev)
        return;
    Surface floor(*dev, 0.0f, 1.0f);
    const auto gained = floor.splat({floor.mark(0, -1.0f, 3.0f, 0), floor.mark(0, 1.0f, 3.0f, 1)});
    CHECK(gained[0] > gained[1]);
    CHECK(gained[1] > 0.0f);
    CHECK(gained[0] + gained[1] == doctest::Approx(floor.count()[0]));
}

TEST_CASE("paint: a press moves thick paint towards the stamp's height")
{
    auto dev = gpu();
    if (!dev)
        return;
    Surface floor(*dev, 0.0f, 1.0f);
    floor.set_stamp(0.6f, 0.2f);
    floor.fill(1.0f, 0.1f);
    const auto before = floor.count();
    CHECK(floor.splat({floor.press(0, 4.0f, 0)}) == std::vector<float>(3, 0.0f));
    CHECK(floor.thickness(8, 8)[0] == doctest::Approx(0.92f).epsilon(0.01));
    CHECK(floor.thickness(8, 8)[1] == doctest::Approx(0.08f).epsilon(0.01));
    CHECK(floor.thickness(0, 0)[0] == doctest::Approx(1.0f));
    floor.splat(std::vector<fx::Splat>(60, floor.press(0, 4.0f)));
    CHECK(floor.thickness(8, 8)[0] == doctest::Approx(0.6f).epsilon(0.01));
    CHECK(floor.count() == before);
}

TEST_CASE("paint: a press leaves thin paint and the other side's paint alone")
{
    auto dev = gpu();
    if (!dev)
        return;
    Surface floor(*dev, 0.0f, 1.0f);
    floor.set_stamp(0.0f, 1.0f);
    const auto kept = [&](float first, float second, int team)
    {
        floor.fill(first, second);
        floor.splat({floor.press(team, 4.0f)});
        const auto now = floor.thickness(8, 8);
        return std::abs(now[0] - first) < 0.001f && std::abs(now[1] - second) < 0.001f;
    };
    CHECK(kept(0.55f, 0.0f, 0));
    CHECK(kept(0.0f, 0.0f, 0));
    CHECK(kept(1.0f, 0.0f, 1));
    CHECK(kept(0.7f, 0.8f, 0));
    CHECK_FALSE(kept(0.0f, 1.0f, 1));
    CHECK(floor.thickness(8, 8)[1] == doctest::Approx(1.05f * threshold).epsilon(0.01));
}

TEST_CASE("paint: each coat adds to the thin parts of a mark")
{
    auto dev = gpu();
    if (!dev)
        return;
    Surface floor(*dev, 0.0f, 1.0f);
    const float thin = 26.0f / 255.0f;
    floor.set_stamp(1.0f, thin);
    const auto painted = [&](float first, float second, float coats)
    {
        floor.fill(first, second);
        const float gained = floor.splat({floor.coated(0, 4.0f, coats, 0)})[0];
        const auto now = floor.thickness(8, 8);
        return std::array<float, 3>{now[0], now[1], gained};
    };
    CHECK(painted(0.0f, 0.0f, 1.0f)[0] == doctest::Approx(thin).epsilon(0.001));
    CHECK(painted(0.0f, 0.0f, 1.0f)[2] == 0.0f);
    CHECK(painted(0.0f, 0.0f, 4.0f)[0] == doctest::Approx(1.0f - std::pow(1.0f - thin, 4.0f)).epsilon(0.001));
    CHECK(painted(0.0f, 0.0f, 4.0f)[2] == doctest::Approx(64.0f));
    CHECK(painted(0.0f, 1.0f, 4.0f)[1] == doctest::Approx(std::pow(1.0f - thin, 4.0f)).epsilon(0.001));
    CHECK(painted(0.0f, 1.0f, 4.0f)[2] == 0.0f);
}

TEST_CASE("paint: several coats equal the same mark several times, also where the old owner holds on")
{
    auto dev = gpu();
    if (!dev)
        return;
    Surface floor(*dev, 0.0f, 1.0f);
    for (const float strength : {0.05f, 0.08f, 0.1f, 0.3f, 1.0f})
        for (const float enemy : {0.0f, 0.32f, 0.42f, 0.6f, 1.0f})
            for (const float own : {0.0f, 0.2f, 0.35f})
            {
                floor.set_stamp(1.0f, strength);
                floor.fill(own, enemy);
                const auto once = floor.splat({floor.coated(0, 4.0f, 4.0f, 0)});
                const auto together = floor.thickness(8, 8);
                floor.fill(own, enemy);
                const auto apart = floor.splat(std::vector<fx::Splat>(4, floor.coated(0, 4.0f, 1.0f, 0)));
                CHECK(floor.thickness(8, 8) == together);
                CHECK(apart == once);
            }
}

TEST_CASE("paint: walls and ignored faces give nothing, slopes count from above")
{
    auto dev = gpu();
    if (!dev)
        return;
    const auto gain = [&](float lean, float kind)
    {
        Surface s(*dev, lean, kind);
        const float gained = s.splat({s.mark(0, 0.0f, 4.0f, 0)})[0];
        CHECK(gained == doctest::Approx(s.count()[0]));
        return gained;
    };
    const float flat = gain(0.0f, 1.0f);
    CHECK(gain(60.0f, 1.0f) == doctest::Approx(flat * 0.5f).epsilon(0.01));
    CHECK(gain(84.0f, 1.0f) > 0.0f);
    CHECK(gain(87.0f, 1.0f) == 0.0f);
    CHECK(gain(87.0f, 2.0f) > 0.0f);
    CHECK(gain(0.0f, 3.0f) == 0.0f);
    CHECK(gain(0.0f, 4.0f) == 0.0f);
}

TEST_CASE("paint: the ground around a point is measured as shares of a circle")
{
    auto dev = gpu();
    if (!dev)
        return;
    for (const float lean : {0.0f, 45.0f, 90.0f})
    {
        Surface s(*dev, lean, 1.0f);
        CHECK(s.around(0.0f, 5.0f).teams[0] == 0.0f);
        s.splat({s.mark(0, -8.0f, 8.0f, -1), s.mark(1, 8.0f, 8.0f, -1)});
        CHECK(s.around(-4.0f, 3.0f).teams[0] > 0.9f);
        CHECK(s.around(4.0f, 3.0f).teams[1] > 0.9f);
        const fx::PaintShares middle = s.around(0.0f, 5.0f);
        CHECK(middle.teams[0] == doctest::Approx(middle.teams[1]).epsilon(0.1));
        CHECK(middle.teams[0] + middle.teams[1] < 1.01f);
        CHECK(s.around(8.0f, 4.0f).teams[1] < 0.6f);
    }
}

TEST_CASE("paint: marks stay on their own side of the floor angle")
{
    const auto dev = gpu();
    if (!dev)
        return;
    const auto lands = [&](float lean, float markLean, float floorAngle)
    {
        Surface s(*dev, lean, 1.0f);
        fx::Splat mark = s.mark(0, 0.0f, 6.0f, 0);
        mark.normalFalloff.y = std::cos(math::radians(markLean));
        mark.normalFalloff.z = std::sin(math::radians(markLean));
        s.splat({mark}, true, std::cos(math::radians(floorAngle)));
        return s.thickness(side / 2, side / 2)[0] > threshold;
    };
    CHECK(lands(80.0f, 0.0f, 85.0f));
    CHECK(!lands(80.0f, 90.0f, 85.0f));
    CHECK(!lands(90.0f, 0.0f, 85.0f));
    CHECK(lands(90.0f, 90.0f, 85.0f));
    CHECK(!lands(50.0f, 0.0f, 45.0f));
    CHECK(lands(50.0f, 60.0f, 45.0f));
    CHECK(!lands(100.0f, 90.0f, 85.0f));
}
