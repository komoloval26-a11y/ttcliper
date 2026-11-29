#pragma once

#include <atomic>
#include <filesystem>
#include <string>
#include <vector>

#include "config.h"
#include "types.h"

namespace tiktokcliper {

struct TranscriptionResult {
    std::vector<TranscriptSegment> segments;
    std::string language;
    bool ok = false;
    bool from_cache = false;
    std::string error;
};

class WhisperEngine {
public:
    // Transcribes a 16 kHz mono PCM WAV produced by the FFmpeg audio pass.
    // The model is loaded once; long VODs are processed in bounded-memory
    // chunks with overlap. The result is cached on disk by source/model hash.
    static TranscriptionResult transcribe(const std::filesystem::path& wav_path,
                                          const std::filesystem::path& source_video,
                                          const AppConfig& config,
                                          ProgressFn progress = nullptr,
                                          std::atomic<bool>* cancel = nullptr);
};

} // namespace tiktokcliper
