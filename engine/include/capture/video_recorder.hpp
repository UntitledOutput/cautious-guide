#pragma once

#include <array>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace graphics
{
    class VideoRecorder
    {
    public:
        VideoRecorder() = default;
        ~VideoRecorder();
        VideoRecorder(const VideoRecorder&) = delete;
        VideoRecorder& operator=(const VideoRecorder&) = delete;

        bool start(const std::string& path, int width, int height, int fps = 60, int crf = 18,
                   const std::string& encoder = "libx264");
        void stop();
        void capture();

        bool recording() const { return pipe != nullptr; }

        double frame_interval() const { return rate > 0 ? 1.0 / rate : 0.0; }

        const std::string& error() const { return lastError; }

        size_t queued() const;

    private:
        static constexpr int slotCount = 3;

        struct Slot
        {
            unsigned pbo = 0;
            void* fence = nullptr;
            bool used = false;
        };

        void collect(Slot& slot);
        void writer_loop();

        std::FILE* pipe = nullptr;
        int w = 0;
        int h = 0;
        int rate = 60;
        std::array<Slot, slotCount> slots{};
        int next = 0;
        std::string lastError;

        std::thread writer;
        mutable std::mutex mutex;
        std::condition_variable cv;
        std::deque<std::vector<std::uint8_t>> frames;
        std::vector<std::vector<std::uint8_t>> spare;
        bool stopping = false;
    };
}
