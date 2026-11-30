#pragma once

#include <atomic>
#include <filesystem>
#include <string>

#include "config.h"
#include "types.h"

namespace tiktokcliper {

class Clipper {
public:
    // Fast stream-copy cut with a frame-accurate re-encode fallback.
    static bool cut(const std::filesystem::path& input,
                    double start,
                    double end,
                    const std::filesystem::path& output,
                    const AppConfig& config,
                    std::atomic<bool>* cancel,
                    ProgressFn progress,
                    std::string* error);
};

} // namespace tiktokcliper
