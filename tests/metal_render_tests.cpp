#include "../engine/src/graphics/shader_library.hpp"
#include "graphics/rhi/rhi_device.hpp"

#include <doctest/doctest.h>
#include <shaderc/shader_compiler.hpp>

#include <array>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace graphics;

namespace
{
    std::unique_ptr<rhi::Device> metal_device()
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

    struct TestShader
    {
        rhi::ShaderId id;
        rhi::ShaderReflection reflection;
    };

    TestShader build(rhi::Device& dev, const std::string& name,
                     const std::vector<std::pair<shaderc::Stage, std::string>>& sources)
    {
        const auto dir = std::filesystem::temp_directory_path() / "engine_metal_tests";
        std::filesystem::create_directories(dir);
        shaderc::ProgramSpec spec;
        spec.name = name;
        for (const auto& [stage, code] : sources)
        {
            const auto path = dir / (name + "." + shaderc::stage_name(stage));
            std::ofstream(path) << code;
            spec.stages[stage] = path.string();
        }
        shaderc::Program program;
        std::string log;
        REQUIRE_MESSAGE(shaderc::compile_program(spec, {}, program, log), log);
        TestShader s;
        s.reflection = shader_reflection(program, dev.backend());
        rhi::ShaderReflection ignored = s.reflection;
        s.id = dev.create_shader(shader_desc(program, dev.backend()), ignored);
        return s;
    }

    u32 slot_of(const TestShader& s, const std::string& name)
    {
        for (const rhi::ShaderBinding& b : s.reflection.bindings)
            if (b.name == name)
                return b.slot;
        FAIL("binding not found: " << name);
        return 0;
    }

    float half_to_float(std::uint16_t h)
    {
        const std::uint32_t sign = std::uint32_t(h & 0x8000) << 16;
        const std::uint32_t exp = (h >> 10) & 0x1F, mant = h & 0x3FF;
        std::uint32_t bits = sign;
        if (exp != 0)
            bits |= ((exp + 112) << 23) | (mant << 13);
        float f;
        std::memcpy(&f, &bits, 4);
        return f;
    }
}

TEST_CASE("metal: orientation, winding, clip depth and default attributes match GL")
{
    auto dev = metal_device();
    if (!dev)
        return;

    const TestShader shader = build(
        *dev, "orient",
        {{shaderc::Stage::Vertex,
          "#version 450\n"
          "layout(location = 0) in vec4 aColor;\n"
          "layout(location = 0) out vec4 vColor;\n"
          "void main() {\n"
          "  vec2 p[6] = vec2[](vec2(-1,-1), vec2(0,-1), vec2(0,0), vec2(-1,-1), vec2(0,0), vec2(-1,0));\n"
          "  vColor = aColor;\n"
          "  gl_Position = vec4(p[gl_VertexIndex], 0.5, 1.0);\n"
          "}\n"},
         {shaderc::Stage::Fragment, "#version 450\n"
                                    "layout(location = 0) in vec4 vColor;\n"
                                    "layout(location = 0) out vec4 outColor;\n"
                                    "layout(location = 1) out vec4 outDepth;\n"
                                    "void main() {\n"
                                    "  outColor = vec4(1.0, vColor.y, vColor.w, 1.0);\n"
                                    "  outDepth = vec4(gl_FragCoord.z, gl_FragCoord.y, 0.0, 1.0);\n"
                                    "}\n"}});
    REQUIRE(shader.id);

    rhi::TextureDesc color;
    color.format = PixelFormat::RGBA8;
    color.width = color.height = 4;
    color.usage = rhi::TextureUsage::RenderTarget | rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferSrc;
    const rhi::TextureId target = dev->create_texture(color);
    color.format = PixelFormat::RGBA16F;
    const rhi::TextureId depthOut = dev->create_texture(color);
    rhi::TextureDesc depth;
    depth.format = PixelFormat::Depth32F;
    depth.width = depth.height = 4;
    depth.usage = rhi::TextureUsage::RenderTarget;
    const rhi::TextureId depthTex = dev->create_texture(depth);

    rhi::GraphicsPipelineDesc pd;
    pd.shader = shader.id;
    pd.raster.cull = rhi::CullMode::Back;
    pd.colorCount = 2;
    pd.colorFormats[0] = PixelFormat::RGBA8;
    pd.colorFormats[1] = PixelFormat::RGBA16F;
    pd.depthFormat = PixelFormat::Depth32F;
    const rhi::PipelineId pso = dev->create_pipeline(pd);
    REQUIRE(pso);

    rhi::RenderPassDesc pass;
    pass.colorCount = 2;
    pass.colors[0].texture = target;
    pass.colors[1].texture = depthOut;
    pass.depth.texture = depthTex;
    rhi::CommandBuffer& cmd = dev->commands();
    cmd.begin_render_pass(pass);
    cmd.set_pipeline(pso);
    cmd.draw(6, 1, 0);
    cmd.end_render_pass();

    std::vector<byte> px(4 * 4 * 4);
    dev->read_texture(target, 0, 0, px);
    auto at = [&](u32 x, u32 y) { return &px[(size_t(y) * 4 + x) * 4]; };
    CHECK(at(0, 0)[0] == 255);
    CHECK(at(0, 0)[1] == 0);
    CHECK(at(0, 0)[2] == 255);
    CHECK(at(1, 1)[0] == 255);
    CHECK(at(3, 3)[0] == 0);
    CHECK(at(0, 3)[0] == 0);
    CHECK(at(3, 0)[0] == 0);

    std::vector<std::uint16_t> d(4 * 4 * 4);
    dev->read_texture(depthOut, 0, 0, {reinterpret_cast<byte*>(d.data()), d.size() * 2});
    CHECK(half_to_float(d[0]) == doctest::Approx(0.75f).epsilon(0.002));
    CHECK(half_to_float(d[1]) == doctest::Approx(0.5f));
    CHECK(half_to_float(d[(1 * 4 + 0) * 4 + 1]) == doctest::Approx(1.5f));

    dev->destroy(pso);
    dev->destroy(shader.id);
    dev->destroy(target);
    dev->destroy(depthOut);
    dev->destroy(depthTex);
}

TEST_CASE("metal: r32ui compute read-modify-write across dispatches")
{
    auto dev = metal_device();
    if (!dev)
        return;

    const TestShader shader =
        build(*dev, "rmw",
              {{shaderc::Stage::Compute, "#version 450\n"
                                         "layout(local_size_x = 4, local_size_y = 4) in;\n"
                                         "layout(r32ui) uniform uimage2D img;\n"
                                         "uniform Params { uint add; };\n"
                                         "void main() {\n"
                                         "  ivec2 p = ivec2(gl_GlobalInvocationID.xy);\n"
                                         "  uint v = imageLoad(img, p).x;\n"
                                         "  imageStore(img, p, uvec4(v * 2u + add + uint(p.x), 0, 0, 0));\n"
                                         "}\n"}});
    REQUIRE(shader.id);
    const rhi::ComputePipelineId pso = dev->create_pipeline(rhi::ComputePipelineDesc{shader.id});
    REQUIRE(pso);

    rhi::TextureDesc td;
    td.format = PixelFormat::R32Uint;
    td.width = td.height = 8;
    td.usage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst |
               rhi::TextureUsage::TransferSrc;
    const rhi::TextureId tex = dev->create_texture(td);
    std::vector<std::uint32_t> init(64);
    for (u32 i = 0; i < 64; ++i)
        init[i] = i;
    dev->upload_texture(tex, 0, 0, {reinterpret_cast<const byte*>(init.data()), init.size() * 4});

    const bool timestamps = dev->caps().timestamps;
    const u32 before = timestamps ? dev->create_timestamp() : 0;
    const u32 after = timestamps ? dev->create_timestamp() : 0;

    rhi::CommandBuffer& cmd = dev->commands();
    cmd.write_timestamp(before);
    cmd.begin_compute_pass("rmw");
    for (std::uint32_t add : {1u, 10u})
    {
        const rhi::TransientAlloc params = dev->allocate_transient(16, rhi::BufferUsage::Uniform);
        std::memcpy(params.cpu, &add, 4);
        cmd.set_compute_pipeline(pso);
        cmd.bind_uniform_buffer(slot_of(shader, "Params"), params.buffer, params.offset, 16);
        cmd.bind_storage_image(slot_of(shader, "img"), tex, Access::ReadWrite);
        cmd.dispatch(2, 2, 1);
        cmd.barrier(rhi::Barrier::StorageImage);
    }
    cmd.end_compute_pass();
    cmd.write_timestamp(after);

    std::vector<std::uint32_t> out(64);
    dev->read_texture(tex, 0, 0, {reinterpret_cast<byte*>(out.data()), out.size() * 4});
    bool ok = true;
    for (u32 i = 0; i < 64; ++i)
    {
        const std::uint32_t x = i % 8;
        const std::uint32_t expected = (i * 2 + 1 + x) * 2 + 10 + x;
        ok = ok && out[i] == expected;
    }
    CHECK(ok);

    if (timestamps)
    {
        std::uint64_t a = 0, b = 0;
        CHECK(dev->timestamp_value(before, a));
        CHECK(dev->timestamp_value(after, b));
        CHECK(b >= a);
        CHECK(b - a < 1'000'000'000ull);
        dev->destroy_timestamp(before);
        dev->destroy_timestamp(after);
    }

    dev->destroy(pso);
    dev->destroy(shader.id);
    dev->destroy(tex);
}

TEST_CASE("metal: cube face copies and mip generation")
{
    auto dev = metal_device();
    if (!dev)
        return;

    rhi::TextureDesc cd;
    cd.type = rhi::TextureType::Cube;
    cd.format = PixelFormat::RGBA8;
    cd.width = cd.height = 16;
    cd.mipLevels = 5;
    cd.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst | rhi::TextureUsage::TransferSrc |
               rhi::TextureUsage::RenderTarget;
    const rhi::TextureId cube = dev->create_texture(cd);

    rhi::TextureDesc fd;
    fd.format = PixelFormat::RGBA8;
    fd.width = fd.height = 16;
    fd.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst | rhi::TextureUsage::TransferSrc;
    const rhi::TextureId face = dev->create_texture(fd);

    for (u32 f = 0; f < 6; ++f)
    {
        std::vector<byte> px(16 * 16 * 4);
        for (size_t i = 0; i < px.size(); i += 4)
        {
            px[i] = byte(f * 40);
            px[i + 1] = byte(255 - f * 40);
            px[i + 2] = byte(f == 3 ? 200 : 0);
            px[i + 3] = 255;
        }
        dev->upload_texture(face, 0, 0, px);
        rhi::TextureRegion from, to;
        from.texture = face;
        to.texture = cube;
        to.slice = f;
        dev->commands().copy_texture(from, to);
    }
    dev->commands().generate_mipmaps(cube);

    for (u32 f = 0; f < 6; ++f)
    {
        std::array<byte, 4> px{};
        dev->read_texture(cube, f, 4, px);
        CHECK(int(px[0]) == doctest::Approx(f * 40).epsilon(0.02));
        CHECK(int(px[1]) == doctest::Approx(255 - f * 40).epsilon(0.02));
        CHECK(int(px[2]) == (f == 3 ? 200 : 0));
    }

    dev->destroy(cube);
    dev->destroy(face);
}
