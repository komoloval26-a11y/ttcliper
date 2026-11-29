#pragma once

#include <atomic>
#include <filesystem>
#include <string>

#include "config.h"

namespace tiktokcliper {

class CoverGenerator {
public:
    static bool generate(const std::filesystem::path& clip_video,
                         const std::filesystem::path& output_png,
                         double score,
                         const std::string& hook,
                         const std::string& streamer,
                         const AppConfig& config,
                         std::atomic<bool>* cancel,
                         std::string* error);
};

} // namespace tiktokcliper
