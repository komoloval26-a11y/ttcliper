#include "whisper_engine.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>

#ifndef TIKTOKCLIPER_NO_WHISPER
#include <whisper.h>
#endif

#include "logger.h"
#include "sha256.h"
#include "util.h"

namespace tiktokcliper {
namespace {

constexpr int kSampleRate = 16000;
constexpr int kHeaderBytes = 44;
constexpr const char* kCacheVersion = "whisper-cache-v1";

struct WavInfo {
    std::filesystem::path path;
    std::uintmax_t file_size = 0;
    std::int64_t total_samples = 0;
    bool ok = false;
};

WavInfo inspect_wav(const std::filesystem::path& path) {
    WavInfo info;
    info.path = path;
    std::ifstream input(path, std::ios::binary);
    if (!input) return info;
    char header[kHeaderBytes]{};
    input.read(header, sizeof(header));
    if (input.gcount() != sizeof(header)) return info;
    if (std::string(header, 4) != "RIFF" || std::string(header + 8, 4) != "WAVE") return info;
    const std::uint16_t channels = static_cast<std::uint8_t>(header[22]) |
        (static_cast<std::uint16_t>(static_cast<std::uint8_t>(header[23])) << 8);
    const std::uint32_t sample_rate = static_cast<std::uint8_t>(header[24]) |
        (static_cast<std::uint32_t>(static_cast<std::uint8_t>(header[25])) << 8) |
        (static_cast<std::uint32_t>(static_cast<std::uint8_t>(header[26])) << 16) |
        (static_cast<std::uint32_t>(static_cast<std::uint8_t>(header[27])) << 24);
    const std::uint16_t bits = static_cast<std::uint8_t>(header[34]) |
        (static_cast<std::uint16_t>(static_cast<std::uint8_t>(header[35])) << 8);
    const std::uint32_t data_bytes = static_cast<std::uint8_t>(header[40]) |
        (static_cast<std::uint32_t>(static_cast<std::uint8_t>(header[41])) << 8) |
        (static_cast<std::uint32_t>(static_cast<std::uint8_t>(header[42])) << 16) |
        (static_cast<std::uint32_t>(static_cast<std::uint8_t>(header[43])) << 24);
    if (channels != 1 || sample_rate != kSampleRate || bits != 16) return info;
    info.file_size = std::filesystem::file_size(path);
    if (info.file_size < kHeaderBytes + 2) return info;
    const std::uint64_t actual_data = info.file_size - kHeaderBytes;
    info.total_samples = static_cast<std::int64_t>(std::min<std::uint64_t>(actual_data, data_bytes) / 2);
    info.ok = info.total_samples > 0;
    return info;
}

bool read_pcm_chunk(std::ifstream& input, std::int64_t first_sample, std::int64_t count,
                    std::vector<float>& out) {
    out.resize(static_cast<std::size_t>(count));
    input.clear();
    input.seekg(static_cast<std::streamoff>(kHeaderBytes + first_sample * 2), std::ios::beg);
    std::vector<std::int16_t> pcm(static_cast<std::size_t>(count));
    input.read(reinterpret_cast<char*>(pcm.data()),
               static_cast<std::streamsize>(pcm.size() * sizeof(std::int16_t)));
    const std::streamsize got = input.gcount();
    if (got <= 0) {
        out.clear();
        return false;
    }
    const std::size_t samples = static_cast<std::size_t>(got) / sizeof(std::int16_t);
    out.resize(samples);
    for (std::size_t i = 0; i < samples; ++i) {
        out[i] = static_cast<float>(pcm[i]) / 32768.0f;
    }
    return !out.empty();
}

std::string language_for(const std::string& configured) {
    if (configured == "ru" || configured == "en" || configured == "auto") return configured;
    return "auto";
}

std::string cache_key(const std::filesystem::path& source,
                      const AppConfig& config) {
    std::error_code ec;
    const auto source_size = std::filesystem::file_size(source, ec);
    const auto source_time = std::filesystem::last_write_time(source, ec).time_since_epoch().count();
    const auto model_size = std::filesystem::file_size(config.whisper.model, ec);
    std::ostringstream key;
    key << kCacheVersion << '|' << path_to_utf8(source) << '|' << source_size << '|'
        << source_time << '|' << path_to_utf8(config.whisper.model) << '|' << model_size
        << '|' << language_for(config.whisper.language) << '|'
        << config.whisper.chunk_sec << '|' << config.whisper.overlap_sec;
    return sha256_hex(key.str());
}

bool load_cache(const std::filesystem::path& path, TranscriptionResult& result) {
    nlohmann::json root;
    if (!read_json_file(path, root, nullptr)) return false;
    if (!root.is_object() || root.value("version", "") != kCacheVersion) return false;
    if (!root.contains("segments") || !root["segments"].is_array()) return false;
    result.segments.clear();
    for (const auto& item : root["segments"]) {
        if (!item.is_object()) continue;
        TranscriptSegment segment;
        segment.start = item.value("start", 0.0);
        segment.end = item.value("end", 0.0);
        segment.text = item.value("text", "");
        if (segment.end > segment.start && !segment.text.empty()) {
            result.segments.push_back(std::move(segment));
        }
    }
    result.language = root.value("language", "");
    result.ok = !result.segments.empty();
    result.from_cache = result.ok;
    return result.ok;
}

void save_cache(const std::filesystem::path& path, const TranscriptionResult& result) {
    nlohmann::json root;
    root["version"] = kCacheVersion;
    root["language"] = result.language;
    root["segments"] = nlohmann::json::array();
    for (const auto& segment : result.segments) {
        root["segments"].push_back({{"start", segment.start},
                                    {"end", segment.end},
                                    {"text", segment.text}});
    }
    std::string error;
    if (!write_json_file(path, root, &error)) {
        LOG_WARN("Не удалось сохранить кэш транскрипции: ", error);
    }
}

#ifndef TIKTOKCLIPER_NO_WHISPER

struct WhisperCallbackState {
    std::atomic<bool>* cancel = nullptr;
    ProgressFn progress;
    int chunk_index = 0;
    int chunk_count = 1;
    int last_percent = -1;
};

void whisper_progress_cb(whisper_context*, whisper_state*, int progress, void* user_data) {
    auto* state = static_cast<WhisperCallbackState*>(user_data);
    if (!state || state->chunk_count <= 0) return;
    const int local = std::clamp(progress, 0, 100);
    const int overall = std::clamp(
        static_cast<int>((static_cast<double>(state->chunk_index) +
                          static_cast<double>(local) / 100.0) * 100.0 /
                         static_cast<double>(state->chunk_count)), 0, 100);
    if (state->progress && overall != state->last_percent) {
        state->last_percent = overall;
        state->progress(overall, "транскрипция " + std::to_string(overall) + "%");
    }
}

bool whisper_encoder_begin_cb(whisper_context*, whisper_state*, void* user_data) {
    auto* state = static_cast<WhisperCallbackState*>(user_data);
    return !(state && state->cancel && state->cancel->load());
}

#endif

} // namespace

TranscriptionResult WhisperEngine::transcribe(const std::filesystem::path& wav_path,
                                              const std::filesystem::path& source_video,
                                              const AppConfig& config,
                                              ProgressFn progress,
                                              std::atomic<bool>* cancel) {
    TranscriptionResult result;
    if (!config.whisper.enabled) {
        result.error = "whisper отключён в config.json";
        return result;
    }
    const WavInfo wav = inspect_wav(wav_path);
    if (!wav.ok) {
        result.error = "не найден корректный WAV 16 кГц mono для транскрипции";
        return result;
    }
    if (!std::filesystem::is_regular_file(config.whisper.model)) {
        result.error = "модель whisper не найдена: " + path_to_utf8(config.whisper.model) +
                       " (запустите scripts/fetch_model.sh или fetch_model.ps1)";
        return result;
    }

    const auto cache_dir = config.paths.cache / "transcripts";
    const auto cache_file = cache_dir / (cache_key(source_video, config) + ".json");
    if (load_cache(cache_file, result)) {
        if (progress) progress(100, "транскрипция из кэша");
        LOG_INFO("Whisper: кэш транскрипции найден, сегментов ", result.segments.size());
        return result;
    }

#ifdef TIKTOKCLIPER_NO_WHISPER
    result.error = "приложение собрано без whisper.cpp (TIKTOKCLIPER_WITH_WHISPER=OFF)";
    return result;
#else
    whisper_context_params context_params = whisper_context_default_params();
    context_params.use_gpu = config.whisper.use_gpu;
    whisper_context* context = whisper_init_from_file_with_params(
        path_to_utf8(config.whisper.model).c_str(), context_params);
    if (!context) {
        result.error = "не удалось загрузить модель whisper: " +
                       path_to_utf8(config.whisper.model);
        return result;
    }
    struct ContextGuard {
        whisper_context* context = nullptr;
        ~ContextGuard() { if (context) whisper_free(context); }
    } guard{context};

    const int threads = config.whisper.threads > 0
        ? config.whisper.threads
        : static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
    const std::int64_t chunk_samples = static_cast<std::int64_t>(config.whisper.chunk_sec) * kSampleRate;
    const std::int64_t overlap_samples = static_cast<std::int64_t>(config.whisper.overlap_sec) * kSampleRate;
    const std::int64_t step_samples = std::max<std::int64_t>(1, chunk_samples - overlap_samples);
    const int chunk_count = static_cast<int>(
        std::max<std::int64_t>(1, (wav.total_samples + step_samples - 1) / step_samples));

    std::ifstream wav_input(wav_path, std::ios::binary);
    if (!wav_input) {
        result.error = "не удалось открыть WAV для whisper";
        return result;
    }

    std::string language = language_for(config.whisper.language);
    bool translate = false;
    bool language_locked = language == "ru" || language == "en";
    std::string detected_language;
    std::vector<float> chunk;

    for (int chunk_index = 0; chunk_index < chunk_count; ++chunk_index) {
        if (cancel && cancel->load()) {
            result.error = "транскрипция отменена";
            return result;
        }
        const std::int64_t first = static_cast<std::int64_t>(chunk_index) * step_samples;
        if (first >= wav.total_samples) break;
        const std::int64_t count = std::min(chunk_samples, wav.total_samples - first);
        if (count < kSampleRate / 2) break;
        if (!read_pcm_chunk(wav_input, first, count, chunk)) break;

        whisper_full_params params = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
        params.n_threads = threads;
        params.translate = translate;
        params.no_context = true;
        params.no_timestamps = false;
        params.single_segment = false;
        params.print_special = false;
        params.print_progress = false;
        params.print_realtime = false;
        params.print_timestamps = false;
        params.token_timestamps = false;
        params.suppress_blank = true;
        params.suppress_nst = true;
        params.language = language.c_str();
        // whisper.cpp v1.7 treats detect_language=true as a detection-only pass:
        // it returns 0 immediately after guessing the language, producing no
        // segments. Passing language="auto" already triggers detection and then
        // continues with transcription, so keep this flag off.
        params.detect_language = false;
        params.temperature = 0.0f;
        params.temperature_inc = 0.0f;

        WhisperCallbackState callback_state;
        callback_state.cancel = cancel;
        callback_state.progress = progress;
        callback_state.chunk_index = chunk_index;
        callback_state.chunk_count = chunk_count;
        params.progress_callback = whisper_progress_cb;
        params.progress_callback_user_data = &callback_state;
        params.encoder_begin_callback = whisper_encoder_begin_cb;
        params.encoder_begin_callback_user_data = &callback_state;

        const int rc = whisper_full(context, params, chunk.data(),
                                    static_cast<int>(chunk.size()));
        if (rc != 0) {
            if (cancel && cancel->load()) {
                result.error = "транскрипция отменена";
            } else {
                result.error = "whisper_full завершился с кодом " + std::to_string(rc);
            }
            return result;
        }

        const int lang_id = whisper_full_lang_id(context);
        if (lang_id >= 0 && detected_language.empty()) {
            const char* lang = whisper_lang_str(lang_id);
            if (lang) detected_language = lang;
        }
        if (!language_locked && !detected_language.empty()) {
            language = detected_language;
            language_locked = true;
            if (language != "ru" && language != "en" &&
                config.whisper.translate_unknown_to_english) {
                LOG_INFO("Whisper: язык ", language,
                         " не RU/EN, последующие чанки переводятся на английский");
                language = "en";
                translate = true;
            }
        }

        const int n_segments = whisper_full_n_segments(context);
        const double chunk_offset = static_cast<double>(first) / kSampleRate;
        const double overlap_skip = (chunk_index == 0 ? 0.0
            : static_cast<double>(overlap_samples) / kSampleRate);
        for (int i = 0; i < n_segments; ++i) {
            const double start = static_cast<double>(whisper_full_get_segment_t0(context, i)) / 100.0;
            const double end = static_cast<double>(whisper_full_get_segment_t1(context, i)) / 100.0;
            std::string text = whisper_full_get_segment_text(context, i);
            text = trim(text);
            if (end <= start || text.empty()) continue;
            if (start < overlap_skip) continue;
            // Whisper occasionally emits bracketed silence markers.
            if (text == "[BLANK_AUDIO]" || text == "(silence)" || text == "[ silence ]") continue;
            TranscriptSegment segment;
            segment.start = chunk_offset + start;
            segment.end = chunk_offset + end;
            segment.text = text;
            if (!result.segments.empty()) {
                auto& last = result.segments.back();
                if (segment.start < last.end - 0.3 && segment.text == last.text) continue;
            }
            result.segments.push_back(std::move(segment));
        }
        if (progress) {
            const int overall = std::clamp(
                static_cast<int>((static_cast<double>(chunk_index + 1) / chunk_count) * 100.0),
                0, 100);
            progress(overall, "транскрипция " + std::to_string(overall) + "%");
        }
    }

    if (result.segments.empty()) {
        result.error = "whisper не распознал речь";
        return result;
    }
    std::sort(result.segments.begin(), result.segments.end(),
              [](const TranscriptSegment& a, const TranscriptSegment& b) {
                  return a.start < b.start;
              });
    result.language = detected_language.empty() ? language : detected_language;
    result.ok = true;
    if (progress) progress(100, "транскрипция готова");
    save_cache(cache_file, result);
    LOG_INFO("Whisper: ", result.segments.size(), " сегментов, язык ", result.language,
             ", кэш ", path_to_utf8(cache_file));
    return result;
#endif
}

} // namespace tiktokcliper
