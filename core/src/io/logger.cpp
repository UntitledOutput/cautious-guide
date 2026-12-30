#include "io/logger.hpp"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <vector>

#ifdef __SWITCH__
#include <switch.h>
#endif

static std::ofstream log_file;
static std::string log_path;
static constexpr size_t kept_logs = 20;

std::string Logger::stamp()
{
    const std::time_t t = std::time(nullptr);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y%m%d_%H%M%S", std::localtime(&t));
    return buf;
}

static std::string line_time()
{
    const auto now = std::chrono::system_clock::now();
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
    char buf[32];
    const size_t n = std::strftime(buf, sizeof(buf), "%H:%M:%S", std::localtime(&t));
    std::snprintf(buf + n, sizeof(buf) - n, ".%03d ", int(ms));
    return buf;
}

static void remove_old_logs()
{
    std::error_code ec;
    for (const std::string_view prefix : {std::string_view(), std::string_view("crash_")})
    {
        std::vector<std::filesystem::path> files;
        for (const auto& entry : std::filesystem::directory_iterator(Logger::directory(), ec))
        {
            const std::string name = entry.path().filename().string();
            const bool ours = prefix.empty() ? name.size() == 19 && name[8] == '_' && name.ends_with(".log")
                                             : name.starts_with(prefix) && name.ends_with(".txt");
            if (ours)
                files.push_back(entry.path());
        }
        std::sort(files.begin(), files.end());
        for (size_t i = 0; i + kept_logs < files.size(); ++i)
            std::filesystem::remove(files[i], ec);
    }
}

Logger::Logger(LogLevel level, std::string_view file, int line): level_(level) {
    buffer_ << "[" << levelToString(level) << "] "
            << stripPath(file) << ":" << line << " - ";
}

Logger::~Logger() {
    buffer_ << '\n';
    std::lock_guard<std::mutex> lock(getMutex());
    std::ostream& out = (level_ == LogLevel::Error) ? std::cerr : std::cout;
#ifdef __SWITCH__
    // shows up in an emulator or an attached debugger
    const std::string text = buffer_.str();
    svcOutputDebugString(text.c_str(), text.size());
#endif
    out << buffer_.str();
    out.flush();

    if (!log_file.is_open()) {
        std::error_code ec;
        std::filesystem::create_directories(directory(), ec);
        log_path = std::string(directory()) + "/" + stamp() + ".log";
        log_file = std::ofstream(log_path);
        remove_old_logs();
    }
    log_file << line_time() << buffer_.str();
    log_file.flush();

#ifdef __SWITCH__
    // the SD card only keeps what was written once the file is closed
    if (level_ >= LogLevel::Warn)
    {
        log_file.close();
        log_file.open(log_path, std::ios::app);
    }
#endif
}

void Logger::setMinLevel(LogLevel level) { minLevel_ = level; }

LogLevel Logger::getMinLevel() { return minLevel_; }

std::mutex & Logger::getMutex() {
    static std::mutex mtx;
    return mtx;
}

std::string Logger::current_file() {
    std::lock_guard<std::mutex> lock(getMutex());
    return log_path;
}
