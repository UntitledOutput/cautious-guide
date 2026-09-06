#include "graphics/rhi/rhi_device.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

using namespace graphics;

namespace
{
    std::unique_ptr<rhi::Device> headless_device()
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

    std::vector<byte> pattern(size_t n, byte seed)
    {
        std::vector<byte> v(n);
        for (size_t i = 0; i < n; ++i)
            v[i] = byte((i * 31 + seed) & 0xFF);
        return v;
    }
}

TEST_CASE("rhi: gpu-only buffer round trip")
{
    auto dev = headless_device();
    if (!dev)
        return;
    const std::vector<byte> data = pattern(1000, 7);
    const rhi::BufferId b = dev->create_buffer(
        {4096, rhi::BufferUsage::Storage | rhi::BufferUsage::TransferDst | rhi::BufferUsage::TransferSrc}, data);

    std::vector<byte> out(4096, 0xCD);
    dev->read_buffer(b, 0, out);
    CHECK(std::equal(data.begin(), data.end(), out.begin()));
    CHECK(out[1000] == 0);
    CHECK(out[4095] == 0);

    const std::vector<byte> patch = pattern(16, 99);
    dev->update_buffer(b, 2000, patch);
    std::vector<byte> part(16);
    dev->read_buffer(b, 2000, part);
    CHECK(part == patch);
    dev->destroy(b);
}

TEST_CASE("rhi: readback buffer sees gpu copies")
{
    auto dev = headless_device();
    if (!dev)
        return;
    const std::vector<byte> data = pattern(256, 3);
    const rhi::BufferId src = dev->create_buffer({256, rhi::BufferUsage::TransferSrc}, data);
    const rhi::BufferId dst = dev->create_buffer({256, rhi::BufferUsage::TransferDst, rhi::MemoryHint::Readback});
    dev->commands().copy_buffer(src, 0, dst, 0, 256);
    dev->commands().fill_buffer(dst, 0, 4, 0xAB);
    std::vector<byte> out(256);
    dev->read_buffer(dst, 0, out);
    CHECK(out[0] == 0xAB);
    CHECK(out[3] == 0xAB);
    CHECK(std::equal(data.begin() + 4, data.end(), out.begin() + 4));
}

TEST_CASE("rhi: texture upload and readback")
{
    auto dev = headless_device();
    if (!dev)
        return;
    for (PixelFormat f :
         {PixelFormat::RGBA8, PixelFormat::RG8, PixelFormat::R8, PixelFormat::R32Uint, PixelFormat::RGBA32F})
    {
        rhi::TextureDesc d;
        d.format = f;
        d.width = 8;
        d.height = 4;
        d.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst | rhi::TextureUsage::TransferSrc;
        const rhi::TextureId t = dev->create_texture(d);
        const std::vector<byte> data = pattern(size_t(8) * 4 * pixel_size(f), byte(f));
        dev->upload_texture(t, 0, 0, data);
        std::vector<byte> out(data.size());
        dev->read_texture(t, 0, 0, out);
        CHECK_MESSAGE(out == data, "format ", int(f));
        dev->destroy(t);
    }
}

TEST_CASE("rhi: rgb8 is expanded and read back as rgb")
{
    auto dev = headless_device();
    if (!dev)
        return;
    rhi::TextureDesc d;
    d.format = PixelFormat::RGB8;
    d.width = 5;
    d.height = 3;
    d.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst | rhi::TextureUsage::TransferSrc;
    const rhi::TextureId t = dev->create_texture(d);
    const std::vector<byte> data = pattern(5 * 3 * 3, 11);
    dev->upload_texture(t, 0, 0, data);
    std::vector<byte> out(data.size());
    dev->read_texture(t, 0, 0, out);
    CHECK(out == data);
}

TEST_CASE("rhi: render pass clear writes the attachment")
{
    auto dev = headless_device();
    if (!dev)
        return;
    rhi::TextureDesc d;
    d.format = PixelFormat::RGBA8;
    d.width = 4;
    d.height = 4;
    d.usage = rhi::TextureUsage::RenderTarget | rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferSrc;
    const rhi::TextureId t = dev->create_texture(d);

    rhi::RenderPassDesc pass;
    pass.colorCount = 1;
    pass.colors[0].texture = t;
    pass.colors[0].load = rhi::LoadOp::Clear;
    pass.colors[0].clear = {0.25f, 0.5f, 1.0f, 1.0f};
    dev->commands().begin_render_pass(pass);
    dev->commands().end_render_pass();

    std::vector<byte> out(4 * 4 * 4);
    dev->read_texture(t, 0, 0, out);
    for (size_t i = 0; i < 16; ++i)
    {
        CHECK(int(out[i * 4 + 0]) == doctest::Approx(64).epsilon(0.02));
        CHECK(int(out[i * 4 + 1]) == doctest::Approx(128).epsilon(0.02));
        CHECK(out[i * 4 + 2] == 255);
        CHECK(out[i * 4 + 3] == 255);
    }
}

TEST_CASE("rhi: blit scales and copy keeps rows in place")
{
    auto dev = headless_device();
    if (!dev)
        return;
    rhi::TextureDesc d;
    d.format = PixelFormat::RGBA8;
    d.width = 2;
    d.height = 2;
    d.usage = rhi::TextureUsage::RenderTarget | rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferSrc |
              rhi::TextureUsage::TransferDst;
    const rhi::TextureId src = dev->create_texture(d);
    const std::array<byte, 16> texels = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255};
    dev->upload_texture(src, 0, 0, texels);

    const rhi::TextureId copy = dev->create_texture(d);
    rhi::TextureRegion a, b;
    a.texture = src;
    b.texture = copy;
    dev->commands().copy_texture(a, b);
    std::vector<byte> copied(16);
    dev->read_texture(copy, 0, 0, copied);
    CHECK(std::equal(texels.begin(), texels.end(), copied.begin()));

    d.width = 4;
    d.height = 4;
    const rhi::TextureId big = dev->create_texture(d);
    rhi::TextureRegion c;
    c.texture = big;
    dev->commands().blit_texture(a, c, rhi::Filter::Nearest);
    std::vector<byte> scaled(4 * 4 * 4);
    dev->read_texture(big, 0, 0, scaled);
    CHECK(scaled[0] == 255);
    CHECK(scaled[1] == 0);
    CHECK(scaled[(3 * 4 + 3) * 4 + 0] == 255);
    CHECK(scaled[(3 * 4 + 3) * 4 + 1] == 255);
    CHECK(scaled[(3 * 4 + 0) * 4 + 2] == 255);
}

TEST_CASE("rhi: transient allocations respect alignment")
{
    auto dev = headless_device();
    if (!dev)
        return;
    const u32 align = dev->caps().uniformAlignment;
    std::uint64_t last = 0;
    for (int i = 0; i < 64; ++i)
    {
        const rhi::TransientAlloc a = dev->allocate_transient(80, rhi::BufferUsage::Uniform);
        CHECK(a.offset % align == 0);
        CHECK(a.cpu != nullptr);
        if (i > 0)
            CHECK(a.offset >= last + 80);
        last = a.offset;
    }
    const rhi::TransientAlloc big = dev->allocate_transient(64u << 20, rhi::BufferUsage::Storage);
    CHECK(big.cpu != nullptr);
}

TEST_CASE("rhi: mipmaps and frame serials")
{
    auto dev = headless_device();
    if (!dev)
        return;
    rhi::TextureDesc d;
    d.format = PixelFormat::RGBA8;
    d.width = 64;
    d.height = 64;
    d.mipLevels = 7;
    d.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst | rhi::TextureUsage::TransferSrc;
    const rhi::TextureId t = dev->create_texture(d);
    std::vector<byte> white(64 * 64 * 4, 255);
    dev->upload_texture(t, 0, 0, white);
    dev->commands().generate_mipmaps(t);
    std::vector<byte> half(32 * 32 * 4);
    dev->read_texture(t, 0, 1, half);
    CHECK(half[0] == 255);
    CHECK(half[3] == 255);
    std::array<byte, 4> top{};
    dev->read_texture(t, 0, 6, top);
    CHECK(top[0] == 255);
    CHECK(top[3] == 255);

    const std::uint64_t before = dev->frame_serial();
    dev->present();
    CHECK(dev->frame_serial() == before + 1);
    dev->wait_idle();
    CHECK(dev->completed_serial() >= before);
}

TEST_CASE("rhi: mip levels upload and read back")
{
    auto dev = headless_device();
    if (!dev)
        return;
    rhi::TextureDesc d;
    d.format = PixelFormat::RGBA8;
    d.width = 4;
    d.height = 4;
    d.mipLevels = 3;
    d.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst | rhi::TextureUsage::TransferSrc;
    const rhi::TextureId t = dev->create_texture(d);
    const std::vector<byte> level1 = pattern(2 * 2 * 4, 5);
    const std::vector<byte> level2 = pattern(4, 9);
    dev->upload_texture(t, 0, 1, level1);
    dev->upload_texture(t, 0, 2, level2);
    std::vector<byte> out1(level1.size()), out2(level2.size());
    dev->read_texture(t, 0, 1, out1);
    dev->read_texture(t, 0, 2, out2);
    CHECK(out1 == level1);
    CHECK(out2 == level2);
}

TEST_CASE("rhi: generated mipmaps reach the last level for every size")
{
    auto dev = headless_device();
    if (!dev)
        return;
    for (u32 size : {2u, 4u, 8u, 16u, 64u})
    {
        u32 levels = 1;
        while ((size >> levels) > 0)
            ++levels;
        rhi::TextureDesc d;
        d.format = PixelFormat::RGBA8;
        d.width = size;
        d.height = size;
        d.mipLevels = levels;
        const rhi::TextureId t = dev->create_texture(d);
        std::vector<byte> white(size_t(size) * size * 4, 255);
        dev->upload_texture(t, 0, 0, white);
        dev->commands().generate_mipmaps(t);
        for (u32 m = 1; m < levels; ++m)
        {
            const u32 s = std::max(size >> m, 1u);
            std::vector<byte> px(size_t(s) * s * 4);
            dev->read_texture(t, 0, m, px);
            CHECK_MESSAGE(px[0] == 255, "size ", size, " mip ", m);
            CHECK_MESSAGE(px[3] == 255, "size ", size, " mip ", m);
        }
        dev->destroy(t);
    }
}
