#include "core/profiler.hpp"

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <numeric>
#include <span>

namespace prof
{
    namespace
    {
        struct Stats
        {
            float avg = 0, p50 = 0, p95 = 0, p99 = 0, max = 0, calls = 0;
        };

        Stats summarize(std::span<const float> values, std::span<const float> calls)
        {
            Stats s;
            if (values.empty())
                return s;
            std::vector<float> sorted(values.begin(), values.end());
            std::sort(sorted.begin(), sorted.end());
            s.avg = std::accumulate(values.begin(), values.end(), 0.0f) / float(values.size());
            s.p50 = sorted[sorted.size() / 2];
            s.p95 = sorted[std::min(sorted.size() - 1, size_t(float(sorted.size()) * 0.95f))];
            s.p99 = sorted[std::min(sorted.size() - 1, size_t(float(sorted.size()) * 0.99f))];
            s.max = sorted.back();
            if (!calls.empty())
                s.calls = std::accumulate(calls.begin(), calls.end(), 0.0f) / float(calls.size());
            return s;
        }

        void push_capped(std::vector<float>& v, float value, size_t cap)
        {
            if (v.size() >= cap * 2)
                v.erase(v.begin(), v.end() - std::ptrdiff_t(cap - 1));
            v.push_back(value);
        }

        std::span<const float> newest(const std::vector<float>& v, size_t cap)
        {
            return std::span<const float>(v).last(std::min(v.size(), cap));
        }

        int depth_of(const std::string& path) { return int(std::count(path.begin(), path.end(), '/')); }

        std::string leaf_of(const std::string& path)
        {
            const size_t cut = path.rfind('/');
            return cut == std::string::npos ? path : path.substr(cut + 1);
        }
    }

    Profiler& Profiler::get()
    {
        static Profiler instance;
        return instance;
    }

    void Profiler::begin_frame()
    {
        if (!enabled)
            return;
        GpuFrame& slot = gpuFrames[frameIndex % gpu_latency];
        if (slot.pending)
            collect_gpu(slot);
        slot.scopes.clear();
        slot.frameIndex = frameIndex;
        slot.pending = true;

        frameCpu.clear();
        frameCpuCalls.clear();
        frameCounters.clear();
        stack.clear();
        gpuStack.clear();
        gpuOpen.clear();
        frameStart = std::chrono::steady_clock::now();
        inFrame = true;
    }

    void Profiler::end_frame()
    {
        if (!enabled || !inFrame)
            return;
        while (!stack.empty())
            pop();
        while (!gpuOpen.empty())
            gpu_pop();
        const float ms =
            std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - frameStart).count();
        push_capped(frameTimes, ms, history);
        keep_spike(ms);

        for (auto& [path, series] : cpu)
            if (!frameCpu.contains(path))
                record(cpu, path, 0.0f, 0.0f, frameIndex);
        for (const auto& [path, value] : frameCpu)
            record(cpu, path, value, frameCpuCalls[path], frameIndex);
        for (auto& [name, series] : counters)
            if (!frameCounters.contains(name))
                record(counters, name, 0.0f, 0.0f, frameIndex);
        for (const auto& [name, value] : frameCounters)
            record(counters, name, value, 0.0f, frameIndex);

        ++frameIndex;
        inFrame = false;
    }

    void Profiler::keep_spike(float ms)
    {
        if (spikes.size() >= spike_count && ms <= spikes.back().ms)
            return;
        Spike spike{ms, frameIndex, {frameCpu.begin(), frameCpu.end()}};
        std::sort(spike.scopes.begin(), spike.scopes.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        const auto at = std::find_if(spikes.begin(), spikes.end(), [ms](const Spike& s) { return s.ms < ms; });
        spikes.insert(at, std::move(spike));
        if (spikes.size() > spike_count)
            spikes.pop_back();
    }

    void Profiler::record(std::unordered_map<std::string, Series>& table, const std::string& path, float value,
                          float calls, size_t frame)
    {
        Series& s = table[path];
        if (s.values.empty())
        {
            const size_t missed =
                frameTimes.size() - std::min(frameTimes.size(), std::max<size_t>(frameIndex - frame, 1));
            s.values.assign(missed, 0.0f);
            s.calls.assign(missed, 0.0f);
        }
        push_capped(s.values, value, history);
        push_capped(s.calls, calls, history);
    }

    void Profiler::push(std::string_view name)
    {
        if (!enabled || !inFrame)
            return;
        std::string path = stack.empty() ? std::string(name) : stack.back().path + "/" + std::string(name);
        stack.push_back({std::move(path), std::chrono::steady_clock::now()});
    }

    void Profiler::pop()
    {
        if (!enabled || !inFrame || stack.empty())
            return;
        const OpenScope& top = stack.back();
        const float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - top.start).count();
        frameCpu[top.path] += ms;
        frameCpuCalls[top.path] += 1.0f;
        stack.pop_back();
    }

    u32 Profiler::acquire_query()
    {
        if (!freeQueries.empty())
        {
            const u32 q = freeQueries.back();
            freeQueries.pop_back();
            return q;
        }
        return gpuTimer ? gpuTimer->create() : 0;
    }

    void Profiler::set_gpu_timer(GpuTimer* timer)
    {
        if (gpuTimer)
        {
            for (GpuFrame& f : gpuFrames)
            {
                for (const GpuScope& s : f.scopes)
                {
                    if (s.begin)
                        gpuTimer->destroy(s.begin);
                    if (s.end)
                        gpuTimer->destroy(s.end);
                }
                f.scopes.clear();
                f.pending = false;
            }
            for (u32 q : freeQueries)
                gpuTimer->destroy(q);
        }
        freeQueries.clear();
        gpuOpen.clear();
        gpuStack.clear();
        gpuTimer = timer;
    }

    void Profiler::gpu_push(std::string_view name)
    {
        if (!enabled || !inFrame || !gpuTimer)
            return;
        std::string path = gpuStack.empty() ? std::string(name) : gpuStack.back() + "/" + std::string(name);
        const u32 q = acquire_query();
        gpuTimer->stamp(q);
        GpuFrame& slot = gpuFrames[frameIndex % gpu_latency];
        slot.scopes.push_back({path, q, 0});
        gpuOpen.push_back(u32(slot.scopes.size() - 1));
        gpuStack.push_back(std::move(path));
    }

    void Profiler::gpu_pop()
    {
        if (!enabled || !inFrame || gpuOpen.empty() || !gpuTimer)
            return;
        GpuFrame& slot = gpuFrames[frameIndex % gpu_latency];
        const u32 q = acquire_query();
        gpuTimer->stamp(q);
        slot.scopes[gpuOpen.back()].end = q;
        gpuOpen.pop_back();
        gpuStack.pop_back();
    }

    void Profiler::collect_gpu(GpuFrame& f)
    {
        std::unordered_map<std::string, float> totals, calls;
        for (const GpuScope& s : f.scopes)
        {
            if (!s.begin || !s.end || !gpuTimer)
                continue;
            const std::uint64_t a = gpuTimer->read(s.begin);
            const std::uint64_t b = gpuTimer->read(s.end);
            totals[s.path] += b > a ? float(double(b - a) / 1.0e6) : 0.0f;
            calls[s.path] += 1.0f;
            freeQueries.push_back(s.begin);
            freeQueries.push_back(s.end);
        }
        for (auto& [path, series] : gpu)
            if (!totals.contains(path))
                record(gpu, path, 0.0f, 0.0f, f.frameIndex);
        for (const auto& [path, value] : totals)
            record(gpu, path, value, calls[path], f.frameIndex);
        f.scopes.clear();
        f.pending = false;
    }

    void Profiler::count(std::string_view name, double value)
    {
        if (!enabled || !inFrame)
            return;
        frameCounters[std::string(name)] += float(value);
    }

    void Profiler::note(std::string_view key, std::string value) { notes[std::string(key)] = std::move(value); }

    void Profiler::restart(size_t frames)
    {
        history = std::max<size_t>(frames, 1);
        cpu.clear();
        gpu.clear();
        counters.clear();
        frameTimes.clear();
        spikes.clear();
    }

    std::string Profiler::brief(size_t frames) const
    {
        const Stats frame = summarize(newest(frameTimes, frames), {});
        std::string out = std::format("{:.1f} fps  avg {:.1f} ms  p95 {:.1f}  max {:.1f}",
                                      frame.avg > 0 ? 1000.0f / frame.avg : 0.0f, frame.avg, frame.p95, frame.max);

        // only the big steps fit on one line
        const auto add = [&](const char* title, const std::unordered_map<std::string, Series>& data, int depth)
        {
            out += std::string("  | ") + title;
            for (const auto& [path, series] : std::map<std::string, Series>(data.begin(), data.end()))
                if (const float avg = summarize(newest(series.values, frames), {}).avg;
                    depth_of(path) <= depth && avg >= 0.1f)
                    out += std::format(" {} {:.1f}", leaf_of(path), avg);
        };
        add("CPU", cpu, 0);
        add("GPU", gpu, 1);

        const auto latest = [&](const char* name)
        {
            const auto it = counters.find(name);
            return it == counters.end() || it->second.values.empty() ? 0.0f : it->second.values.back();
        };
        out += std::format("  | memory {:.0f}", latest("memory_mb"));
        if (const float limit = latest("memory_limit_mb"); limit > 0.0f)
            out += std::format(" of {:.0f}", limit);
        out += " MB";
        if (const float graphics = latest("memory_graphics_mb"); graphics > 0.0f)
            out += std::format(" ({:.0f} graphics)", graphics);
        return out;
    }

    std::string Profiler::dump(const std::string& directory)
    {
        std::filesystem::create_directories(directory);
        const std::time_t now = std::time(nullptr);
        std::tm local{};
#ifdef _WIN32
        localtime_s(&local, &now);
#else
        localtime_r(&now, &local);
#endif
        char stamp[32];
        std::strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", &local);
        const std::string path = directory + "/profile_" + stamp + ".txt";
        std::ofstream out(path);

        const Stats frame = summarize(newest(frameTimes, history), {});
        out << std::format("frames {}  avg {:.2f} ms ({:.1f} fps)  p50 {:.2f}  p95 {:.2f}  p99 {:.2f}  max {:.2f}\n",
                           std::min(frameTimes.size(), history), frame.avg, frame.avg > 0 ? 1000.0f / frame.avg : 0.0f,
                           frame.p50, frame.p95, frame.p99, frame.max);
        for (const auto& [k, v] : std::map<std::string, std::string>(notes.begin(), notes.end()))
            out << k << ": " << v << "\n";

        const auto table = [&](const char* title, const std::unordered_map<std::string, Series>& data)
        {
            out << "\n" << title << " (ms per frame)\n";
            out << std::format("{:<52} {:>8} {:>8} {:>8} {:>8} {:>7}\n", "scope", "avg", "p50", "p95", "max", "calls");
            const std::map<std::string, Series> ordered(data.begin(), data.end());
            for (const auto& [p, s] : ordered)
            {
                const Stats st = summarize(newest(s.values, history), newest(s.calls, history));
                const std::string label = std::string(size_t(depth_of(p)) * 2, ' ') + leaf_of(p);
                out << std::format("{:<52} {:>8.3f} {:>8.3f} {:>8.3f} {:>8.3f} {:>7.1f}\n", label, st.avg, st.p50,
                                   st.p95, st.max, st.calls);
            }
        };
        out << "\nWorst frames\n";
        for (const Spike& s : spikes)
        {
            out << std::format("frame {:>6}  {:>8.2f} ms ", s.frame, s.ms);
            for (size_t i = 0; i < std::min<size_t>(s.scopes.size(), 8); ++i)
                out << std::format(" {}={:.1f}", s.scopes[i].first, s.scopes[i].second);
            out << "\n";
        }
        table("CPU", cpu);
        table("GPU", gpu);

        out << "\nCounters (per frame)\n";
        out << std::format("{:<52} {:>12} {:>12} {:>12}\n", "counter", "avg", "p95", "max");
        const std::map<std::string, Series> ordered(counters.begin(), counters.end());
        for (const auto& [name, s] : ordered)
        {
            const Stats st = summarize(newest(s.values, history), {});
            out << std::format("{:<52} {:>12.1f} {:>12.1f} {:>12.1f}\n", name, st.avg, st.p95, st.max);
        }
        return path;
    }
}
