#include "io/logger.hpp"
#include <fstream>

static std::ofstream log_file;

std::string stamp_now()
{
    const std::time_t t = std::time(nullptr);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y%m%d_%H%M%S", std::localtime(&t));
    return buf;
}

Logger::Logger(LogLevel level, std::string_view file, int line): level_(level) {
    buffer_ << "[" << levelToString(level) << "] "
            << stripPath(file) << ":" << line << " - ";

    if (!log_file.is_open()) {
        std::filesystem::create_directories("logs");
        log_file = std::ofstream("logs/"+stamp_now()+".log");
    }
}

Logger::~Logger() {
    buffer_ << '\n';
    std::lock_guard<std::mutex> lock(getMutex());
    std::ostream& out = (level_ == LogLevel::Error) ? std::cerr : std::cout;
    out << buffer_.str();
    out.flush();

    log_file << buffer_.str();
    log_file.flush();
}

void Logger::setMinLevel(LogLevel level) { minLevel_ = level; }

LogLevel Logger::getMinLevel() { return minLevel_; }

std::mutex & Logger::getMutex() {
    static std::mutex mtx;
    return mtx;
}
