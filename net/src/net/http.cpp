#include "net/http.hpp"

#include <curl/curl.h>

#include <mutex>
#include <string>
#include <utility>

namespace net
{
    namespace
    {
        std::once_flag curl_once;
        std::mutex agent_mutex;
        std::string agent = "engine";

        std::string user_agent()
        {
            std::lock_guard lock(agent_mutex);
            return agent;
        }

        size_t on_write(char* data, size_t size, size_t count, void* user)
        {
            static_cast<std::string*>(user)->append(data, size * count);
            return size * count;
        }
    }

    HttpClient::HttpClient()
    {
        std::call_once(curl_once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
        worker = std::thread(&HttpClient::worker_loop, this);
    }

    HttpClient::~HttpClient()
    {
        {
            std::lock_guard lock(mutex);
            stopping = true;
        }
        wake.notify_all();
        if (worker.joinable())
            worker.join();
    }

    std::uint64_t HttpClient::request(std::string method, std::string url, std::string body,
                                      std::vector<std::string> headers)
    {
        std::lock_guard lock(mutex);
        const std::uint64_t id = nextId++;
        jobs.push_back({id, std::move(method), std::move(url), std::move(body), std::move(headers)});
        wake.notify_one();
        return id;
    }

    std::vector<HttpResponse> HttpClient::take()
    {
        std::lock_guard lock(mutex);
        std::vector<HttpResponse> out;
        out.swap(done);
        return out;
    }

    void HttpClient::set_user_agent(std::string value)
    {
        std::lock_guard lock(agent_mutex);
        agent = std::move(value);
    }

    HttpResponse HttpClient::perform(const std::string& method, const std::string& url, const std::string& body,
                                     const std::vector<std::string>& headers, long timeoutSeconds)
    {
        std::call_once(curl_once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
        HttpResponse out;
        CURL* curl = curl_easy_init();
        if (!curl)
        {
            out.error = "curl_easy_init failed";
            return out;
        }

        curl_slist* list = nullptr;
        for (const std::string& h : headers)
            list = curl_slist_append(list, h.c_str());
        if (!body.empty())
            list = curl_slist_append(list, "Content-Type: application/json");

        char errorBuf[CURL_ERROR_SIZE] = {};
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method.c_str());
        if (!body.empty() || method == "POST")
        {
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, long(body.size()));
        }
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, list);
        const std::string agentName = user_agent();
        curl_easy_setopt(curl, CURLOPT_USERAGENT, agentName.c_str());
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeoutSeconds);
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_write);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &out.body);
        curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errorBuf);

        const CURLcode result = curl_easy_perform(curl);
        if (result == CURLE_OK)
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &out.status);
        else
            out.error = errorBuf[0] ? std::string(errorBuf) : std::string(curl_easy_strerror(result));

        curl_slist_free_all(list);
        curl_easy_cleanup(curl);
        return out;
    }

    void HttpClient::worker_loop()
    {
        for (;;)
        {
            Job job;
            {
                std::unique_lock lock(mutex);
                wake.wait(lock, [&] { return stopping || !jobs.empty(); });
                if (stopping)
                    return;
                job = std::move(jobs.front());
                jobs.pop_front();
            }
            HttpResponse response = perform(job.method, job.url, job.body, job.headers);
            response.id = job.id;
            std::lock_guard lock(mutex);
            done.push_back(std::move(response));
        }
    }
}
