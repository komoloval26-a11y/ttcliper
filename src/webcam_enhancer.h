#pragma once

#include <atomic>
#include <filesystem>
#include <string>

#include "config.h"
#include "types.h"

namespace tiktokcliper {

class WebcamEnhancer {
public:
    static std::string fallback_filter_chain(const EnhanceConfig& config);

    // Optional Real-ESRGAN path. It extracts frames, upscales them with
    // real-esrgan-ncnn-vulkan, applies the denoise/unsharp chain and rebuilds
    // the video with the original audio. Returns false when the binary or any
    // step is unavailable; the caller then uses the ffmpeg filter fallback.
    static bool enhance_video(const std::filesystem::path& input,
                              const std::filesystem::path& output,
                              const AppConfig& config,
                              std::atomic<bool>* cancel,
                              ProgressFn progress,
                              std::string* error);

    static bool real_esrgan_available(const AppConfig& config);
};

} // namespace tiktokcliper
