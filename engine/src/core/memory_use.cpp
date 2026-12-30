#include "core/memory_use.hpp"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
// clang-format off
#include <windows.h>
#include <psapi.h> // needs windows.h first
// clang-format on
#elif defined(__APPLE__)
#include <mach/mach.h>
#elif defined(__SWITCH__)
#include <malloc.h>

extern "C" char* fake_heap_start;
extern "C" char* fake_heap_end;
#else
#include <fstream>
#include <unistd.h>
#endif

namespace prof
{
    MemoryUse memory_use()
    {
        MemoryUse memory;
#if defined(_WIN32)
        PROCESS_MEMORY_COUNTERS counters{};
        if (K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)))
            memory.used = counters.PagefileUsage;
#elif defined(__APPLE__)
        task_vm_info_data_t info{};
        mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
        if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS)
            memory.used = info.phys_footprint;
#elif defined(__SWITCH__)
        // the console hands over the whole heap at the start so only malloc knows whats really used
        memory.used = mallinfo().uordblks;
        memory.limit = u64(fake_heap_end - fake_heap_start);
#else
        std::ifstream file("/proc/self/statm");
        u64 total = 0, resident = 0;
        if (file >> total >> resident)
            memory.used = resident * u64(sysconf(_SC_PAGESIZE));
#endif
        return memory;
    }
}
