#include "io/crash_handler.hpp"

#include "io/logger.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <string>
#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
#elif defined(__SWITCH__)
#include <switch.h>
#else
#include <execinfo.h>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace
{
    constexpr int max_frames = 64;
    std::atomic<bool> crashed{false};
    char crashPath[512]{};

    void remember_path()
    {
        std::error_code ec;
        std::filesystem::create_directories(Logger::directory(), ec);
        const std::string path = (std::filesystem::path(Logger::directory()) / ("crash_" + Logger::stamp() + ".txt")).string();
        std::snprintf(crashPath, sizeof(crashPath), "%s", path.c_str());
    }

    void on_terminate()
    {
        try
        {
            if (const std::exception_ptr e = std::current_exception())
                std::rethrow_exception(e);
            LOG(Error) << "terminate called without an exception";
        }
        catch (const std::exception& e)
        {
            LOG(Error) << "unhandled exception: " << e.what();
        }
        catch (...)
        {
            LOG(Error) << "unhandled exception of an unknown type";
        }
        std::abort();
    }

#ifdef _WIN32
    LONG WINAPI on_exception(EXCEPTION_POINTERS* info)
    {
        if (crashed.exchange(true))
            return EXCEPTION_CONTINUE_SEARCH;
        FILE* out = std::fopen(crashPath, "w");
        if (!out)
            return EXCEPTION_CONTINUE_SEARCH;
        std::fprintf(out, "exception 0x%08lx at %p\n", info->ExceptionRecord->ExceptionCode,
                     info->ExceptionRecord->ExceptionAddress);
        const HANDLE process = GetCurrentProcess();
        SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME);
        SymInitialize(process, nullptr, TRUE);
        CONTEXT context = *info->ContextRecord;
        STACKFRAME64 frame{};
        frame.AddrPC.Mode = frame.AddrFrame.Mode = frame.AddrStack.Mode = AddrModeFlat;
#if defined(_M_ARM64)
        const DWORD machine = IMAGE_FILE_MACHINE_ARM64;
        frame.AddrPC.Offset = context.Pc;
        frame.AddrFrame.Offset = context.Fp;
        frame.AddrStack.Offset = context.Sp;
#else
        const DWORD machine = IMAGE_FILE_MACHINE_AMD64;
        frame.AddrPC.Offset = context.Rip;
        frame.AddrFrame.Offset = context.Rbp;
        frame.AddrStack.Offset = context.Rsp;
#endif
        for (int i = 0; i < max_frames && StackWalk64(machine, process, GetCurrentThread(), &frame, &context, nullptr,
                                                      SymFunctionTableAccess64, SymGetModuleBase64, nullptr);
             ++i)
        {
            if (frame.AddrPC.Offset == 0)
                break;
            alignas(SYMBOL_INFO) char storage[sizeof(SYMBOL_INFO) + 512]{};
            auto* symbol = reinterpret_cast<SYMBOL_INFO*>(storage);
            symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
            symbol->MaxNameLen = 511;
            DWORD64 offset = 0;
            const bool named = SymFromAddr(process, frame.AddrPC.Offset, &offset, symbol);
            const DWORD64 base = SymGetModuleBase64(process, frame.AddrPC.Offset);
            std::fprintf(out, "%2d  +0x%llx  %s + %llu\n", i, static_cast<unsigned long long>(frame.AddrPC.Offset - base),
                         named ? symbol->Name : "?", static_cast<unsigned long long>(offset));
        }
        std::fclose(out);
        return EXCEPTION_CONTINUE_SEARCH;
    }

    void on_signal(int number)
    {
        if (!crashed.load())
        {
            EXCEPTION_RECORD record{};
            record.ExceptionCode = DWORD(number);
            CONTEXT context{};
            RtlCaptureContext(&context);
            EXCEPTION_POINTERS info{&record, &context};
            on_exception(&info);
        }
        std::signal(number, SIG_DFL);
        std::raise(number);
    }
#elif !defined(__SWITCH__)
    alignas(16) char signalStack[64 * 1024];

    void write_text(int fd, const char* text) { (void)!::write(fd, text, std::strlen(text)); }

    void on_signal(int number, siginfo_t* info, void*)
    {
        if (!crashed.exchange(true))
        {
            const int fd = ::open(crashPath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
            const char* name = number == SIGSEGV   ? "SIGSEGV"
                               : number == SIGBUS  ? "SIGBUS"
                               : number == SIGILL  ? "SIGILL"
                               : number == SIGFPE  ? "SIGFPE"
                               : number == SIGABRT ? "SIGABRT"
                                                   : "signal";
            void* frames[max_frames];
            const int n = ::backtrace(frames, max_frames);
            for (const int out : {fd, STDERR_FILENO})
            {
                if (out < 0)
                    continue;
                write_text(out, "crash: ");
                write_text(out, name);
                char address[2 + 16 + 2] = " 0x0000000000000000";
                std::uintptr_t value = reinterpret_cast<std::uintptr_t>(info ? info->si_addr : nullptr);
                for (int i = 18; i > 2; --i, value >>= 4)
                    address[i] = "0123456789abcdef"[value & 15];
                write_text(out, address);
                write_text(out, "\n");
                ::backtrace_symbols_fd(frames, n, out);
            }
            if (fd >= 0)
                ::close(fd);
        }
        ::signal(number, SIG_DFL);
        ::raise(number);
    }
#endif
}

#ifdef __SWITCH__
extern "C"
{
    alignas(16) u8 __nx_exception_stack[0x4000];
    u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);

    void __libnx_exception_handler(ThreadExceptionDump* dump)
    {
        if (crashed.exchange(true))
            return;

        FILE* out = std::fopen(crashPath, "w");
        if (!out)
            return;

        // offsets into the program so addr2line can name them
        MemoryInfo program{};
        u32 page = 0;
        svcQueryMemory(&program, &page, reinterpret_cast<u64>(&__libnx_exception_handler));
        const u64 base = program.addr;
        const auto write = [out](const char* format, auto... values)
        {
            std::fprintf(out, format, values...);
            std::printf(format, values...);
        };
        write("exception 0x%x at 0x%llx\n", dump->error_desc, static_cast<unsigned long long>(dump->far.x));
        write(" 0  +0x%llx\n", static_cast<unsigned long long>(dump->pc.x - base));
        write(" 1  +0x%llx\n", static_cast<unsigned long long>(dump->lr.x - base));

        const u64* frame = reinterpret_cast<const u64*>(dump->fp.x);
        for (int i = 2; i < max_frames && frame && reinterpret_cast<u64>(frame) % 16 == 0; ++i)
        {
            write("%2d  +0x%llx\n", i, static_cast<unsigned long long>(frame[1] - base));
            const u64* next = reinterpret_cast<const u64*>(frame[0]);
            if (next <= frame)
                break;
            frame = next;
        }
        std::fflush(stdout);
        std::fclose(out);
    }
}
#endif

void io::install_crash_handler()
{
    remember_path();
    std::set_terminate(on_terminate);
#ifdef _WIN32
    SetUnhandledExceptionFilter(on_exception);
    std::signal(SIGABRT, on_signal);
#elif !defined(__SWITCH__)
    void* warm[1];
    ::backtrace(warm, 1);
    stack_t stack{};
    stack.ss_sp = signalStack;
    stack.ss_size = sizeof(signalStack);
    ::sigaltstack(&stack, nullptr);
    struct sigaction action{};
    action.sa_sigaction = on_signal;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&action.sa_mask);
    for (const int number : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT})
        ::sigaction(number, &action, nullptr);
#endif
}

std::string io::newest_crash_file()
{
    std::string newest;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(Logger::directory(), ec))
        if (const std::string name = entry.path().filename().string(); name.starts_with("crash_"))
            newest = std::max(newest, entry.path().string());
    return newest;
}
