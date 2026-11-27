#include "net/download.hpp"

#include <curl/curl.h>
#include <picosha2.h>
#include <zip.h>

#include <array>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <system_error>

namespace net
{
    namespace
    {
        struct Transfer
        {
            DownloadJob* job;
            std::FILE* file;
            std::string* body;
            const std::atomic<bool>* stopping;
        };

        size_t on_write(char* data, size_t size, size_t count, void* user)
        {
            auto* t = static_cast<Transfer*>(user);
            const size_t bytes = size * count;
            if (t->body)
            {
                t->body->append(data, bytes);
                return bytes;
            }
            return std::fwrite(data, 1, bytes, t->file);
        }

        int on_progress(void* user, curl_off_t dltotal, curl_off_t dlnow, curl_off_t, curl_off_t)
        {
            auto* t = static_cast<Transfer*>(user);
            t->job->total.store(std::uint64_t(dltotal));
            t->job->received.store(std::uint64_t(dlnow));
            return (t->job->cancel.load() || t->stopping->load()) ? 1 : 0;
        }

        std::FILE* open_for_write(const std::filesystem::path& p)
        {
#ifdef _WIN32
            return _wfopen(p.c_str(), L"wb");
#else
            return std::fopen(p.c_str(), "wb");
#endif
        }

        std::string sha256_file(const std::filesystem::path& p)
        {
            std::ifstream in(p, std::ios::binary);
            return picosha2::hash256_hex_string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }

        void restore_permissions(zip_t* archive, zip_int64_t index, const std::filesystem::path& path) {
#ifndef _WIN32
            zip_uint8_t opsys = 0;
            zip_uint32_t attributes = 0;
            if (zip_file_get_external_attributes(archive, zip_uint64_t(index), 0, &opsys, &attributes) != 0)
                return;
            if (opsys != ZIP_OPSYS_UNIX)
                return;

            const auto mode = static_cast<std::filesystem::perms>((attributes >> 16) & 0777);
            if (mode == std::filesystem::perms::none)
                return;

            std::error_code ec;
            std::filesystem::permissions(path, mode, std::filesystem::perm_options::replace, ec);
            if (ec)
                throw std::runtime_error("Failed to set permissions on " + path.string() + ": " + ec.message());
#else
            (void)archive;
            (void)index;
            (void)path;
#endif
        }

        void extract_and_delete(const std::filesystem::path& zip_path, const std::filesystem::path& dest_dir) {
            int err = 0;
            std::unique_ptr<zip_t, decltype(&zip_close)> archive(
                zip_open(zip_path.string().c_str(), ZIP_RDONLY, &err),
                &zip_close
            );

            if (!archive) {
                zip_error_t zerr;
                zip_error_init_with_code(&zerr, err);
                std::string msg = zip_error_strerror(&zerr);
                zip_error_fini(&zerr);
                throw std::runtime_error("Failed to open zip: " + msg);
            }

            create_directories(dest_dir);
            const std::filesystem::path canonical_dest = weakly_canonical(dest_dir);
            const zip_int64_t num_entries = zip_get_num_entries(archive.get(), 0);

            for (zip_int64_t i = 0; i < num_entries; ++i) {
                struct zip_stat sb;
                if (zip_stat_index(archive.get(), i, 0, &sb) != 0) {
                    throw std::runtime_error("Failed to stat entry at index " + std::to_string(i));
                }

                const std::string entry_name(sb.name);
                const std::filesystem::path out_path = weakly_canonical(dest_dir / entry_name);

                if (out_path.string().find(canonical_dest.string()) != 0) {
                    throw std::runtime_error("Blocked path traversal attempt: " + entry_name);
                }

                if (entry_name.ends_with('/')) {
                    create_directories(out_path);
                    continue;
                }

                create_directories(out_path.parent_path());

                std::unique_ptr<zip_file_t, decltype(&zip_fclose)> zfile(
                    zip_fopen_index(archive.get(), i, 0),
                    &zip_fclose
                );
                if (!zfile) {
                    throw std::runtime_error("Failed to open entry: " + entry_name);
                }

                std::ofstream out_file(out_path, std::ios::binary);
                if (!out_file) {
                    throw std::runtime_error("Failed to create output file: " + out_path.string());
                }

                std::array<char, 8192> buffer;
                zip_int64_t bytes_read = 0;
                while ((bytes_read = zip_fread(zfile.get(), buffer.data(), buffer.size())) > 0) {
                    out_file.write(buffer.data(), bytes_read);
                }

                if (bytes_read < 0) {
                    throw std::runtime_error("Error reading data for: " + entry_name);
                }

                out_file.close();
                restore_permissions(archive.get(), i, out_path);
            }

            archive.reset();
            remove(zip_path);
        }

    }

    Downloader::Downloader()
    {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        worker = std::thread(&Downloader::worker_loop, this);
    }

    Downloader::~Downloader()
    {
        {
            std::lock_guard lock(mutex);
            stopping.store(true);
        }
        wake.notify_all();
        if (worker.joinable())
            worker.join();
        curl_global_cleanup();
    }

    std::shared_ptr<DownloadJob> Downloader::enqueue(std::string url, std::filesystem::path dest, std::string expectedSha256,
                                                     std::vector<std::string> headers)
    {
        auto job = std::make_shared<DownloadJob>();
        job->url = std::move(url);
        job->dest = std::move(dest);
        job->expectedSha256 = std::move(expectedSha256);
        job->headers = std::move(headers);
        push(job);
        return job;
    }

    std::shared_ptr<DownloadJob> Downloader::enqueue_text(std::string url, std::vector<std::string> headers)
    {
        auto job = std::make_shared<DownloadJob>();
        job->url = std::move(url);
        job->headers = std::move(headers);
        job->toMemory = true;
        push(job);
        return job;
    }

    void Downloader::push(std::shared_ptr<DownloadJob> job)
    {
        {
            std::lock_guard lock(mutex);
            queue.push_back(std::move(job));
        }
        wake.notify_one();
    }

    void Downloader::fail(DownloadJob& job, std::string message)
    {
        {
            std::lock_guard lock(job.errorMutex);
            job.error = std::move(message);
        }
        job.state.store(JobState::Failed);
    }

    void Downloader::worker_loop()
    {
        CURL* curl = curl_easy_init();

        for (;;)
        {
            std::shared_ptr<DownloadJob> job;
            {
                std::unique_lock lock(mutex);
                wake.wait(lock, [&] { return stopping.load() || !queue.empty(); });
                if (stopping.load())
                    break;
                job = std::move(queue.front());
                queue.pop_front();
            }

            if (job->cancel.load())
            {
                job->state.store(JobState::Cancelled);
                continue;
            }

            job->state.store(JobState::Running);
            if (curl)
                run(curl, *job);
            else
                fail(*job, "curl_easy_init failed");
        }

        if (curl)
            curl_easy_cleanup(curl);

        std::lock_guard lock(mutex);
        for (auto& job : queue)
            job->state.store(JobState::Cancelled);
        queue.clear();
    }

    void Downloader::run(void* handle, DownloadJob& job)
    {
        CURL* curl = static_cast<CURL*>(handle);
        std::error_code ec;

        std::filesystem::path part;
        std::FILE* file = nullptr;
        if (!job.toMemory)
        {
            std::filesystem::create_directories(job.dest.parent_path(), ec);
            part = job.dest;
            part += ".part";
            file = open_for_write(part);
            if (!file)
            {
                fail(job, "could not open " + part.string());
                return;
            }
        }

        curl_slist* headerList = nullptr;
        for (const auto& header : job.headers)
            headerList = curl_slist_append(headerList, header.c_str());

        Transfer transfer{&job, file, job.toMemory ? &job.body : nullptr, &stopping};
        char errorBuf[CURL_ERROR_SIZE] = {};

        curl_easy_reset(curl);
        curl_easy_setopt(curl, CURLOPT_URL, job.url.c_str());
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "GambitPC-Launcher");
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headerList);
        curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_write);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &transfer);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, on_progress);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &transfer);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errorBuf);

        const CURLcode result = curl_easy_perform(curl);
        curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, nullptr);
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, nullptr);
        curl_slist_free_all(headerList);
        if (file)
            std::fclose(file);

        if (result != CURLE_OK)
        {
            if (!part.empty())
                std::filesystem::remove(part, ec);
            if (result == CURLE_ABORTED_BY_CALLBACK)
                job.state.store(JobState::Cancelled);
            else
                fail(job, errorBuf[0] ? std::string(errorBuf) : std::string(curl_easy_strerror(result)));
            return;
        }

        if (job.toMemory)
        {
            job.state.store(JobState::Done);
            return;
        }

        if (!job.expectedSha256.empty() && sha256_file(part) != job.expectedSha256)
        {
            std::filesystem::remove(part, ec);
            fail(job, "checksum mismatch for " + job.dest.filename().string());
            return;
        }

        std::filesystem::rename(part, job.dest, ec);
        if (ec)
        {
            std::filesystem::remove(part, ec);
            fail(job, "could not move download into place: " + ec.message());
            return;
        }

        if (job.dest.extension() == ".zip")
        {
            try
            {
                extract_and_delete(job.dest, job.dest.parent_path());
            }
            catch (const std::exception& e)
            {
                fail(job, "could not extract " + job.dest.filename().string() + ": " + e.what());
                return;
            }
        }

        job.state.store(JobState::Done);
    }
}
