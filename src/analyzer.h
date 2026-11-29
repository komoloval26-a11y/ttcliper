#pragma once

#include <atomic>
#include <filesystem>
#include <string>
#include <vector>

#include "config.h"
#include "types.h"

namespace tiktokcliper {

struct AnalysisResult {
    bool ok = false;
    double duration = 0.0;
    std::vector<ClipCandidate> candidates;
    std::vector<TranscriptSegment> transcript;
    std::string language;
    std::string error;
    std::vector<std::string> warnings;
};

class Analyzer {
public:
    static AnalysisResult analyze(const std::filesystem::path& video,
                                  const AppConfig& config,
                                  const std::filesystem::path& work_dir,
                                  ProgressFn progress = nullptr,
                                  std::atomic<bool>* cancel = nullptr);
};

// Convenience wrapper matching the public API described in the README.
std::vector<ClipCandidate> find_moments(const std::filesystem::path& video,
                                        const AppConfig& config,
                                        const std::filesystem::path& work_dir,
                                        ProgressFn progress = nullptr,
                                        std::atomic<bool>* cancel = nullptr,
                                        std::string* error = nullptr);

} // namespace tiktokcliper
