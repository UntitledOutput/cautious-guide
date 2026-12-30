#include "capture/video_recorder.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#define popen _popen
#define pclose _pclose
#elif defined(__SWITCH__)
// nothing to start ffmpeg with on a console
#define popen(command, mode) nullptr
#define pclose(pipe)
#endif

namespace graphics
{
    VideoRecorder::~VideoRecorder() { stop(); }

    bool VideoRecorder::start(const std::string& path, int width, int height, int fps, int crf,
                              const std::string& encoder)
    {
        stop();
        w = width & ~1;
        h = height & ~1;
        rate = fps;
        if (w <= 0 || h <= 0)
        {
            lastError = "invalid capture size";
            return false;
        }
        if (!readback)
        {
            lastError = "the renderer can't capture video";
            return false;
        }

        const std::string quality =
            encoder == "libx264" ? " -preset veryfast -crf " + std::to_string(crf) : " -cq " + std::to_string(crf);
        const std::string cmd = "ffmpeg -y -loglevel error -f rawvideo -pix_fmt rgba -s " + std::to_string(w) + "x" +
                                std::to_string(h) + " -r " + std::to_string(fps) + " -i - -vf vflip -c:v " + encoder +
                                quality + " -pix_fmt yuv420p \"" + path + "\"";
#ifdef _WIN32
        pipe = popen(cmd.c_str(), "wb");
#else
        pipe = popen(cmd.c_str(), "w");
#endif
        if (!pipe)
        {
            lastError = "couldn't start ffmpeg, is it on PATH?";
            return false;
        }

        readback->begin(w, h, slotCount);
        for (Slot& s : slots)
            s.used = false;
        next = 0;
        lastError.clear();

        stopping = false;
        paused = false;
        writer = std::thread(&VideoRecorder::writer_loop, this);
        return true;
    }

    void VideoRecorder::collect(int index)
    {
        Slot& s = slots[size_t(index)];
        if (!s.used)
            return;
        s.used = false;

        std::vector<std::uint8_t> buffer;
        {
            std::lock_guard lock(mutex);
            if (!spare.empty())
            {
                buffer = std::move(spare.back());
                spare.pop_back();
            }
        }
        buffer.resize(size_t(w) * size_t(h) * 4);

        if (readback->collect(index, buffer))
        {
            {
                std::lock_guard lock(mutex);
                frames.push_back(std::move(buffer));
            }
            cv.notify_one();
        }
    }

    void VideoRecorder::capture()
    {
        if (!pipe || paused)
            return;

        collect(next);
        readback->capture(next);
        slots[size_t(next)].used = true;

        next = (next + 1) % slotCount;
    }

    void VideoRecorder::writer_loop()
    {
        for (;;)
        {
            std::vector<std::uint8_t> frame;
            {
                std::unique_lock lock(mutex);
                cv.wait(lock, [&] { return stopping || !frames.empty(); });
                if (frames.empty())
                    return;
                frame = std::move(frames.front());
                frames.pop_front();
            }
            std::fwrite(frame.data(), 1, frame.size(), pipe);
            std::lock_guard lock(mutex);
            spare.push_back(std::move(frame));
        }
    }

    size_t VideoRecorder::queued() const
    {
        std::lock_guard lock(mutex);
        return frames.size();
    }

    void VideoRecorder::stop()
    {
        if (!pipe)
            return;

        for (int i = 0; i < slotCount; ++i)
            collect((next + i) % slotCount);
        if (readback)
            readback->end();

        {
            std::lock_guard lock(mutex);
            stopping = true;
        }
        cv.notify_one();
        if (writer.joinable())
            writer.join();

        pclose(pipe);
        pipe = nullptr;
        frames.clear();
        spare.clear();
    }
}
