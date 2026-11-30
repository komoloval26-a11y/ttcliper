#pragma once

#include <atomic>
#include <filesystem>
#include <string>

#include "config.h"
#include "types.h"

namespace tiktokcliper {

class Compositor {
public:
    // Composes a 1080x1920 vertical clip. `webcam` may be null for a single
    // stream; a configured normalized webcam_bbox then enables the overlay
    // layout. Otherwise a centered 9:16 crop is used.
    static bool compose(const std::filesystem::path& gameplay,
                        const std::filesystem::path* webcam,
                        double duration,
                        const AppConfig& config,
                        bool enhance_webcam,
                        const std::filesystem::path& output,
                        std::atomic<bool>* cancel,
                        ProgressFn progress,
                        std::string* error);
};

} // namespace tiktokcliper
