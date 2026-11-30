#pragma once

#include <functional>
#include <string>
#include <vector>

namespace tiktokcliper {

struct TranscriptSegment {
    double start = 0.0;
    double end = 0.0;
    std::string text;
};

struct ClipCandidate {
    double start = 0.0;
    double end = 0.0;
    double score = 0.0;
    double audio_score = 0.0;
    double motion_score = 0.0;
    double llm_score = 0.0;
    std::string reason;
    std::string hook;
    int window_index = 0;
    bool semantic = false;
};

using ProgressFn = std::function<void(int percent, const std::string& stage)>;

} // namespace tiktokcliper
