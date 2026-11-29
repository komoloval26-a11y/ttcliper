#pragma once

#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include <nlohmann/json.hpp>

#include "config.h"

namespace tiktokcliper {

class ClipStore;
class Profile;

// Owns the single active download/analysis/clipping job and exposes a
// thread-safe JSON snapshot for the HTTP API. One job at a time keeps the
// heavy FFmpeg work predictable and avoids two jobs fighting over the GPU.
class TaskManager {
public:
    TaskManager(const AppConfig& config, ClipStore& store, Profile& profile);
    ~TaskManager();

    TaskManager(const TaskManager&) = delete;
    TaskManager& operator=(const TaskManager&) = delete;

    // Returns a job id, or an empty string with `error` set.
    std::string start(const std::string& url, std::string* error = nullptr);
    bool cancel();
    nlohmann::json status() const;
    nlohmann::json history() const;
    bool busy() const;
    void shutdown();

private:
    void worker(std::string job_id, std::string url, AppConfig config);

    const AppConfig& config_;
    ClipStore& store_;
    Profile& profile_;

    mutable std::mutex mutex_;
    std::mutex start_mutex_;
    std::thread worker_;
    std::shared_ptr<std::atomic<bool>> cancel_;
    nlohmann::json current_ = nullptr;
    std::deque<nlohmann::json> history_;
    bool shutting_down_ = false;
};

} // namespace tiktokcliper
