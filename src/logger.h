#pragma once

#include <atomic>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

namespace tiktokcliper {

enum class LogLevel { Trace = 0, Debug, Info, Warn, Error };

class Logger {
public:
    static Logger& instance() {
        static Logger logger;
        return logger;
    }

    void init(const std::filesystem::path& file, LogLevel level = LogLevel::Info) {
        std::lock_guard<std::mutex> lock(mutex_);
        level_ = level;
        file_path_ = file;
        if (!file.empty()) {
            std::error_code ec;
            if (!file.parent_path().empty()) {
                std::filesystem::create_directories(file.parent_path(), ec);
            }
            file_.open(file, std::ios::out | std::ios::app);
        }
        initialized_ = true;
    }

    void shutdown() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (file_.is_open()) {
            file_.flush();
            file_.close();
        }
        initialized_ = false;
    }

    void set_level(LogLevel level) { level_.store(level); }

    template <typename... Args>
    void log(LogLevel level, Args&&... args) {
        if (static_cast<int>(level) < static_cast<int>(level_.load())) {
            return;
        }
        std::ostringstream stream;
        (stream << ... << std::forward<Args>(args));
        write(level, stream.str());
    }

    static const char* level_name(LogLevel level) {
        switch (level) {
            case LogLevel::Trace: return "TRACE";
            case LogLevel::Debug: return "DEBUG";
            case LogLevel::Info:  return "INFO";
            case LogLevel::Warn:  return "WARN";
            case LogLevel::Error: return "ERROR";
        }
        return "INFO";
    }

private:
    Logger() = default;

    static std::string timestamp() {
        using namespace std::chrono;
        const auto now = system_clock::now();
        const auto time = system_clock::to_time_t(now);
        const auto ms = duration_cast<milliseconds>(now.time_since_epoch()) % 1000;
        std::tm tm{};
#ifdef _WIN32
        localtime_s(&tm, &time);
#else
        localtime_r(&time, &tm);
#endif
        std::ostringstream out;
        out << std::put_time(&tm, "%Y-%m-%d %H:%M:%S") << '.'
            << std::setw(3) << std::setfill('0') << ms.count();
        return out.str();
    }

    void write(LogLevel level, const std::string& message) {
        const std::string line = timestamp() + " [" + level_name(level) + "] " + message;
        std::lock_guard<std::mutex> lock(mutex_);
        if (level == LogLevel::Error) {
            std::cerr << line << '\n';
        } else {
            std::cout << line << '\n';
        }
        if (file_.is_open()) {
            file_ << line << '\n';
            file_.flush();
        }
    }

    std::mutex mutex_;
    std::ofstream file_;
    std::filesystem::path file_path_;
    std::atomic<LogLevel> level_{LogLevel::Info};
    bool initialized_ = false;
};

} // namespace tiktokcliper

#define LOG_TRACE(...) ::tiktokcliper::Logger::instance().log(::tiktokcliper::LogLevel::Trace, __VA_ARGS__)
#define LOG_DEBUG(...) ::tiktokcliper::Logger::instance().log(::tiktokcliper::LogLevel::Debug, __VA_ARGS__)
#define LOG_INFO(...)  ::tiktokcliper::Logger::instance().log(::tiktokcliper::LogLevel::Info,  __VA_ARGS__)
#define LOG_WARN(...)  ::tiktokcliper::Logger::instance().log(::tiktokcliper::LogLevel::Warn,  __VA_ARGS__)
#define LOG_ERROR(...) ::tiktokcliper::Logger::instance().log(::tiktokcliper::LogLevel::Error, __VA_ARGS__)
