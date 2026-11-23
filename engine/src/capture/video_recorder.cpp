#include "capture/video_recorder.hpp"

#include <glad/glad.h>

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

        for (Slot& s : slots)
        {
            glGenBuffers(1, &s.pbo);
            glBindBuffer(GL_PIXEL_PACK_BUFFER, s.pbo);
            glBufferData(GL_PIXEL_PACK_BUFFER, GLsizeiptr(w) * h * 4, nullptr, GL_STREAM_READ);
            s.fence = nullptr;
            s.used = false;
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        next = 0;
        lastError.clear();

        stopping = false;
        writer = std::thread(&VideoRecorder::writer_loop, this);
        return true;
    }

    void VideoRecorder::collect(Slot& s)
    {
        if (!s.used)
            return;

        glClientWaitSync(static_cast<GLsync>(s.fence), GL_SYNC_FLUSH_COMMANDS_BIT, GLuint64(1000000000));
        glDeleteSync(static_cast<GLsync>(s.fence));
        s.fence = nullptr;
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

        glBindBuffer(GL_PIXEL_PACK_BUFFER, s.pbo);
        if (const void* data = glMapBuffer(GL_PIXEL_PACK_BUFFER, GL_READ_ONLY))
        {
            std::memcpy(buffer.data(), data, buffer.size());
            glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
            {
                std::lock_guard lock(mutex);
                frames.push_back(std::move(buffer));
            }
            cv.notify_one();
        }
    }

    void VideoRecorder::capture()
    {
        if (!pipe)
            return;

        Slot& s = slots[size_t(next)];
        collect(s);

        glBindBuffer(GL_PIXEL_PACK_BUFFER, s.pbo);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadBuffer(GL_BACK);
        glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        s.fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        s.used = true;
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);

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
            collect(slots[size_t((next + i) % slotCount)]);
        for (Slot& s : slots)
        {
            glDeleteBuffers(1, &s.pbo);
            s.pbo = 0;
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);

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
