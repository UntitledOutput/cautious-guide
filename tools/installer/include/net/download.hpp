#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace net
{
    enum class JobState : std::uint8_t
    {
        Queued,
        Running,
        Done,
        Failed,
        Cancelled
    };

    struct DownloadJob
    {
        std::string url;
        std::filesystem::path dest;
        std::string expectedSha256;
        std::vector<std::string> headers;
        bool toMemory = false;

        std::atomic<std::uint64_t> received{0};
        std::atomic<std::uint64_t> total{0};
        std::atomic<JobState> state{JobState::Queued};
        std::atomic<bool> cancel{false};

        std::string error_message()
        {
            std::lock_guard lock(errorMutex);
            return error;
        }

        bool finished() const
        {
            const JobState s = state.load();
            return s == JobState::Done || s == JobState::Failed || s == JobState::Cancelled;
        }

        std::string text() const
        {
            return state.load() == JobState::Done ? body : std::string();
        }

        float progress() const
        {
            const std::uint64_t t = total.load();
            return t ? float(double(received.load()) / double(t)) : 0.0f;
        }

    private:
        friend class Downloader;
        std::mutex errorMutex;
        std::string error;
        std::string body;
    };

    class Downloader
    {
    public:
        Downloader();
        ~Downloader();
        Downloader(const Downloader&) = delete;
        Downloader& operator=(const Downloader&) = delete;

        std::shared_ptr<DownloadJob> enqueue(std::string url, std::filesystem::path dest, std::string expectedSha256 = {},
                                             std::vector<std::string> headers = {});
        std::shared_ptr<DownloadJob> enqueue_text(std::string url, std::vector<std::string> headers = {});

    private:
        void worker_loop();
        void push(std::shared_ptr<DownloadJob> job);
        void run(void* handle, DownloadJob& job);
        static void fail(DownloadJob& job, std::string message);

        std::mutex mutex;
        std::condition_variable wake;
        std::deque<std::shared_ptr<DownloadJob>> queue;
        std::atomic<bool> stopping{false};
        std::thread worker;
    };
}
