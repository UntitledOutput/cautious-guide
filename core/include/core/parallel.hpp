#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <future>
#include <thread>
#include <vector>

namespace core
{
    template <class F>
    void parallel_for(std::size_t count, F&& body)
    {
        const std::size_t workers = std::min<std::size_t>(count, std::clamp(std::thread::hardware_concurrency() / 2, 1u, 8u));
        std::atomic<std::size_t> next = 0;
        const auto run = [&]
        {
            for (std::size_t i = next++; i < count; i = next++)
                body(i);
        };
        std::vector<std::future<void>> others;
        for (std::size_t w = 1; w < workers; ++w)
            others.push_back(std::async(std::launch::async, run));
        run();
        for (std::future<void>& other : others)
            other.get();
    }
}
