#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace net
{
    struct HttpResponse
    {
        std::uint64_t id = 0;
        long status = 0;
        std::string body;
        std::string error;

        bool ok() const { return status >= 200 && status < 300; }
    };

    class HttpClient
    {
    public:
        HttpClient();
        ~HttpClient();
        HttpClient(const HttpClient&) = delete;
        HttpClient& operator=(const HttpClient&) = delete;

        std::uint64_t request(std::string method, std::string url, std::string body = {},
                              std::vector<std::string> headers = {});
        std::vector<HttpResponse> take();

        static void set_user_agent(std::string agent);

        static HttpResponse perform(const std::string& method, const std::string& url, const std::string& body,
                                    const std::vector<std::string>& headers, long timeoutSeconds = 10);

    private:
        struct Job
        {
            std::uint64_t id;
            std::string method;
            std::string url;
            std::string body;
            std::vector<std::string> headers;
        };

        void worker_loop();

        std::mutex mutex;
        std::condition_variable wake;
        std::deque<Job> jobs;
        std::vector<HttpResponse> done;
        std::uint64_t nextId = 1;
        bool stopping = false;
        std::thread worker;
    };
}
