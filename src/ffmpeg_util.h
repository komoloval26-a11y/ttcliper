#pragma once

#include <atomic>
#include <filesystem>
#include <string>
#include <vector>

#include "process_runner.h"
#include "types.h"

namespace tiktokcliper {

struct FfmpegRunResult {
    bool ok = false;
    bool cancelled = false;
    std::string error;
    ProcessResult process;
};

FfmpegRunResult run_ffmpeg(const std::string& ffmpeg,
                           const std::vector<std::string>& arguments,
                           double expected_duration_sec,
                           const std::filesystem::path& cwd,
                           std::atomic<bool>* cancel,
                           ProgressFn progress,
                           const std::string& stage);

std::string ffmpeg_time_arg(double seconds);

} // namespace tiktokcliper
