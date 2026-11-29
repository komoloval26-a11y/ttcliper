#pragma once

#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tiktokcliper {

struct ProcessResult {
    int exit_code = -1;
    bool started = false;
    bool cancelled = false;
    bool timed_out = false;
    std::string stdout_text;
    std::string stderr_text;
    std::string error;

    bool ok() const {
        return started && !cancelled && !timed_out && error.empty() && exit_code == 0;
    }

    std::string output_tail(std::size_t max_chars = 4000) const;
};

struct ProcessOptions {
    std::filesystem::path cwd;
    std::atomic<bool>* cancel = nullptr;
    std::function<void(std::string_view)> on_stdout;
    std::function<void(std::string_view)> on_stderr;
    int timeout_sec = 0;
};

// Runs a program directly (no shell). All strings are UTF-8.
ProcessResult run_process(const std::vector<std::string>& args,
                          const ProcessOptions& options = {});

// Resolves a command in PATH (or an explicit relative/absolute path).
std::optional<std::filesystem::path> find_executable(std::string_view name);
bool command_exists(std::string_view name);

// Used by the tests and by the HTTP API to produce readable diagnostics.
std::string quote_windows_arg(const std::string& arg);

} // namespace tiktokcliper
