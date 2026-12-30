#pragma once
#include "core/types.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace prof
{
    class GpuTimer
    {
    public:
        virtual ~GpuTimer() = default;
        virtual u32 create() = 0;
        virtual void stamp(u32 query) = 0;
        virtual std::uint64_t read(u32 query) = 0;
        virtual void destroy(u32 query) = 0;
    };

    class Profiler
    {
    public:
        static Profiler& get();

        void set_gpu_timer(GpuTimer* timer);

        void begin_frame();
        void end_frame();

        void push(std::string_view name);
        void pop();

        void gpu_push(std::string_view name);
        void gpu_pop();

        void count(std::string_view name, double value);
        void note(std::string_view key, std::string value);

        void restart(size_t frames);
        std::string dump(const std::string& directory);
        std::string brief(size_t frames) const; // one line about the newest frames

        bool enabled = true;

    private:
        struct Series
        {
            std::vector<float> values;
            std::vector<float> calls;
        };

        struct OpenScope
        {
            std::string path;
            std::chrono::steady_clock::time_point start;
        };

        struct GpuScope
        {
            std::string path;
            u32 begin = 0;
            u32 end = 0;
        };

        struct GpuFrame
        {
            std::vector<GpuScope> scopes;
            size_t frameIndex = 0;
            bool pending = false;
        };

        struct Spike
        {
            float ms = 0.0f;
            size_t frame = 0;
            std::vector<std::pair<std::string, float>> scopes;
        };

        static constexpr size_t spike_count = 12;
        static constexpr size_t gpu_latency = 4;

        void record(std::unordered_map<std::string, Series>& table, const std::string& path, float value,
                    float calls, size_t frame);
        void collect_gpu(GpuFrame& f);
        void keep_spike(float ms);
        u32 acquire_query();

        std::unordered_map<std::string, Series> cpu;
        std::unordered_map<std::string, Series> gpu;
        std::unordered_map<std::string, Series> counters;
        std::unordered_map<std::string, float> frameCpu;
        std::unordered_map<std::string, float> frameCpuCalls;
        std::unordered_map<std::string, float> frameCounters;
        std::unordered_map<std::string, std::string> notes;
        std::vector<OpenScope> stack;
        std::vector<std::string> gpuStack;
        std::vector<u32> gpuOpen;
        std::array<GpuFrame, gpu_latency> gpuFrames;
        std::vector<u32> freeQueries;
        GpuTimer* gpuTimer = nullptr;
        std::vector<float> frameTimes;
        std::vector<Spike> spikes;
        std::chrono::steady_clock::time_point frameStart;
        size_t history = 600;
        size_t frameIndex = 0;
        bool inFrame = false;
    };

    class Scope
    {
    public:
        explicit Scope(std::string_view name) { Profiler::get().push(name); }
        ~Scope() { Profiler::get().pop(); }
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
    };

    class GpuScope
    {
    public:
        explicit GpuScope(std::string_view name) { Profiler::get().gpu_push(name); }
        ~GpuScope() { Profiler::get().gpu_pop(); }
        GpuScope(const GpuScope&) = delete;
        GpuScope& operator=(const GpuScope&) = delete;
    };
}
