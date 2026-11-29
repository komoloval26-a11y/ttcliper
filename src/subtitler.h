#pragma once

#include <atomic>
#include <filesystem>
#include <string>
#include <vector>

#include "config.h"
#include "types.h"

namespace tiktokcliper {

class Subtitler {
public:
    // Creates an SRT in clip-local time from the single full-VOD transcript.
    static bool write_srt(const std::vector<TranscriptSegment>& transcript,
                          double clip_start,
                          double clip_end,
                          const AppConfig& config,
                          const std::filesystem::path& srt_path,
                          std::string* error);

    // Burns SRT with libass via the FFmpeg CLI. The working directory is the
    // clip directory, so no Windows path escaping is needed in the filter.
    static bool burn(const std::filesystem::path& input,
                     const std::filesystem::path& srt_path,
                     const AppConfig& config,
                     const std::filesystem::path& output,
                     std::atomic<bool>* cancel,
                     ProgressFn progress,
                     std::string* error);

    static std::string text_for_clip(const std::vector<TranscriptSegment>& transcript,
                                     double clip_start,
                                     double clip_end,
                                     std::size_t max_bytes = 6000);
};

} // namespace tiktokcliper
