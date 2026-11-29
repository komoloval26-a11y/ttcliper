#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>

#include <nlohmann/json.hpp>

#include "config.h"

namespace tiktokcliper {

struct DownloadResult {
    std::filesystem::path video_path;
    std::filesystem::path chat_path;
    nlohmann::json meta;
    bool ok = false;
    bool cancelled = false;
    std::string error;
};

using DownloadProgressFn = std::function<void(int percent, const std::string& message)>;

bool is_supported_video_url(std::string_view url);
std::string normalize_video_url(std::string_view url, std::string* error = nullptr);

DownloadResult download(const std::string& url,
                        const std::filesystem::path& out_dir,
                        const AppConfig& config,
                        DownloadProgressFn progress = nullptr,
                        std::atomic<bool>* cancel = nullptr);

} // namespace tiktokcliper
