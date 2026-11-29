#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <thread>

#include "config.h"

namespace httplib {
class Server;
}

namespace tiktokcliper {

class ClipStore;
class Profile;
class TaskManager;

class WebServer {
public:
    WebServer(const AppConfig& config, TaskManager& tasks, ClipStore& store, Profile& profile);
    ~WebServer();

    WebServer(const WebServer&) = delete;
    WebServer& operator=(const WebServer&) = delete;

    bool start(std::string* error = nullptr);
    void stop();
    bool running() const { return running_.load(); }
    std::string url() const;

private:
    void register_routes();

    const AppConfig& config_;
    TaskManager& tasks_;
    ClipStore& store_;
    Profile& profile_;
    std::unique_ptr<httplib::Server> server_;
    std::thread thread_;
    std::atomic<bool> running_{false};
};

} // namespace tiktokcliper
