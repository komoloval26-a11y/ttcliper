#pragma once

#include <atomic>
#include <filesystem>
#include <string>
#include <vector>

#include <opencv2/core.hpp>

#include "types.h"

namespace tiktokcliper {

struct AudioAnalysis {
    bool has_audio = false;
    double duration = 0.0;
    int sample_rate = 16000;
    std::vector<double> rms_per_sec;
    std::vector<double> zcr_per_sec;
};

struct MotionAnalysis {
    bool has_video = false;
    double duration = 0.0;
    int sample_fps = 5;
    std::vector<double> motion_per_sec;
    std::vector<double> sharpness_per_sec;
};

double probe_media_duration(const std::filesystem::path& path);

bool analyze_audio_stream(const std::filesystem::path& path,
                          int target_sample_rate,
                          const std::filesystem::path& wav_out,
                          AudioAnalysis& out,
                          ProgressFn progress,
                          std::atomic<bool>* cancel,
                          std::string* error);

bool analyze_motion_stream(const std::filesystem::path& path,
                           int width,
                           int height,
                           int sample_fps,
                           MotionAnalysis& out,
                           ProgressFn progress,
                           std::atomic<bool>* cancel,
                           std::string* error);

std::string ffmpeg_error_string(int error_code);

} // namespace tiktokcliper
