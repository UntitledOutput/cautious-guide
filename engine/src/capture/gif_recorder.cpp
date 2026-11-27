#include "capture/gif_recorder.hpp"

#include "graphics/render.hpp"

#include <cstdio>
#include <cstring>

#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include <gif.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

namespace graphics
{
    GifRecorder::GifRecorder(int width, int height, int fps, double seconds) : outW(width), outH(height)
    {
        delayCs = fps > 0 ? 100 / fps : 4;
        if (delayCs < 2)
            delayCs = 2;
        interval = delayCs / 100.0;

        const size_t frames = size_t(seconds / interval + 0.5);
        const size_t bytes = size_t(outW) * outH * 4;
        ring.resize(frames > 0 ? frames : 1, std::vector<std::uint8_t>(bytes));
        scratch.resize(bytes);
    }

    GifRecorder::~GifRecorder()
    {
        for (auto& job : jobs)
            if (job.thread.joinable())
                job.thread.join();
        jobs.clear();
    }

    void GifRecorder::save(std::string path)
    {
        if (count == 0)
            return;

        std::vector<std::vector<std::uint8_t>> frames;
        frames.reserve(count);
        const size_t start = (head + ring.size() - count) % ring.size();
        for (size_t i = 0; i < count; ++i)
            frames.push_back(ring[(start + i) % ring.size()]);

        std::erase_if(jobs,
                      [](Job& job)
                      {
                          if (!job.done->load())
                              return false;
                          job.thread.join();
                          return true;
                      });

        auto done = std::make_shared<std::atomic<bool>>(false);
        std::thread worker(
            [frames = std::move(frames), path = std::move(path), w = outW, h = outH, d = delayCs, done]
            {
                GifWriter writer{};
                if (GifBegin(&writer, path.c_str(), uint32_t(w), uint32_t(h), uint32_t(d)))
                {
                    for (const auto& f : frames)
                        GifWriteFrame(&writer, f.data(), uint32_t(w), uint32_t(h), uint32_t(d));
                    GifEnd(&writer);
                    std::fprintf(stderr, "[gif] saved %s (%zu frames)\n", path.c_str(), frames.size());
                }
                else
                {
                    std::fprintf(stderr, "[gif] failed to open %s\n", path.c_str());
                }
                done->store(true);
            });
        jobs.push_back(Job{std::move(worker), std::move(done)});
    }

    void GifRecorder::capture(double dt, RenderMgr& renderer)
    {
        if (!enabled)
            return;

        acc += dt;
        if (acc < interval)
            return;
        acc -= interval;
        if (acc > interval)
            acc = 0.0;

        capture_frame(renderer);
    }

    void GifRecorder::capture_frame(RenderMgr& renderer)
    {
        if (!enabled)
            return;

        if (!renderer.read_backbuffer_scaled(outW, outH, scratch))
            return;

        auto& dst = ring[head];
        const size_t row = size_t(outW) * 4;
        for (int y = 0; y < outH; ++y)
            std::memcpy(&dst[size_t(y) * row], &scratch[size_t(outH - 1 - y) * row], row);
        for (size_t i = 3; i < dst.size(); i += 4)
            dst[i] = 255;

        head = (head + 1) % ring.size();
        if (count < ring.size())
            ++count;
    }
}
