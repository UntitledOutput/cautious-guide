#pragma once

#include <iostream>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <memory>
#include <cstdio>
#include <string_view>

enum class LogLevel {
    Debug,
    Info,
    Warn,
    Error
};

template<typename ... Args>
std::string string_format(const std::string& format, Args ... args) {
    int size_s = std::snprintf(nullptr, 0, format.c_str(), args ...) + 1;
    if (size_s <= 0) {
        throw std::runtime_error("Error during formatting.");
    }

    auto size = static_cast<size_t>(size_s);
    std::unique_ptr<char[]> buf(new char[size]);
    std::snprintf(buf.get(), size, format.c_str(), args ...);

    return std::string(buf.get(), buf.get() + size - 1);
}

class Logger {
public:
    Logger(LogLevel level, std::string_view file, int line);

    ~Logger();

    template <typename T>
    Logger& operator<<(const T& value) {
        buffer_ << value;
        return *this;
    }

    Logger& operator<<(std::ostream& (*manip)(std::ostream&)) {
        buffer_ << manip;
        return *this;
    }

    static void setMinLevel(LogLevel level);

    static LogLevel getMinLevel();

    static constexpr const char* directory() { return "logs"; }

    static std::string current_file();

    static std::string stamp();

private:
    LogLevel level_;
    std::ostringstream buffer_;
    static inline LogLevel minLevel_ = LogLevel::Debug;

    static std::mutex& getMutex();

    static constexpr std::string_view levelToString(LogLevel level) {
        switch (level) {
            case LogLevel::Debug: return "DEBUG";
            case LogLevel::Info:  return "INFO";
            case LogLevel::Warn:  return "WARN";
            case LogLevel::Error: return "ERROR";
        }
        return "UNKNOWN";
    }

    static constexpr std::string_view stripPath(std::string_view path) {
        auto pos = path.find_last_of("/\\");
        return (pos == std::string_view::npos) ? path : path.substr(pos + 1);
    }
};

#define LOG(level) \
    if (LogLevel::level < Logger::getMinLevel()) {} \
    else Logger(LogLevel::level, __FILE__, __LINE__)
