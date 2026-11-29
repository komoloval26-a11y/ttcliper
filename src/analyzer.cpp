#include "analyzer.h"

#include <algorithm>
#include <cmath>
#include <future>
#include <map>
#include <mutex>
#include <numeric>
#include <sstream>

#include "llm.h"
#include "logger.h"
#include "media.h"
#include "util.h"
#include "whisper_engine.h"

namespace tiktokcliper {
namespace {

struct Window {
    int index = 0;
    double start = 0.0;
    double end = 0.0;
    double audio = 0.0;
    double motion = 0.0;
    double llm = 0.0;
    double score = 0.0;
    std::string text;
    std::string reason;
    std::string hook;
    bool semantic = false;
};

double mean(const std::vector<double>& values, std::size_t begin, std::size_t end) {
    if (begin >= end || begin >= values.size()) return 0.0;
    end = std::min(end, values.size());
    if (begin >= end) return 0.0;
    double sum = 0.0;
    for (std::size_t i = begin; i < end; ++i) sum += values[i];
    return sum / static_cast<double>(end - begin);
}

double percentile(std::vector<double> values, double p) {
    if (values.empty()) return 0.0;
    std::sort(values.begin(), values.end());
    const double position = std::clamp(p, 0.0, 1.0) * static_cast<double>(values.size() - 1);
    const auto lower = static_cast<std::size_t>(std::floor(position));
    const auto upper = static_cast<std::size_t>(std::ceil(position));
    if (lower == upper) return values[lower];
    const double weight = position - static_cast<double>(lower);
    return values[lower] * (1.0 - weight) + values[upper] * weight;
}

std::vector<double> zscores(const std::vector<double>& values,
                            const std::function<double(double)>& transform) {
    std::vector<double> result(values.size(), 0.0);
    if (values.empty()) return result;
    std::vector<double> transformed(values.size());
    for (std::size_t i = 0; i < values.size(); ++i) transformed[i] = transform(values[i]);
    const double avg = std::accumulate(transformed.begin(), transformed.end(), 0.0) /
                       static_cast<double>(transformed.size());
    double variance = 0.0;
    for (double value : transformed) {
        const double delta = value - avg;
        variance += delta * delta;
    }
    variance /= static_cast<double>(transformed.size());
    const double stddev = std::sqrt(std::max(1e-12, variance));
    for (std::size_t i = 0; i < transformed.size(); ++i) {
        result[i] = (transformed[i] - avg) / stddev;
    }
    return result;
}

double top_fraction_mean(const std::vector<double>& values, double fraction) {
    if (values.empty()) return 0.0;
    std::vector<double> sorted = values;
    std::sort(sorted.begin(), sorted.end(), std::greater<>());
    const std::size_t count = std::max<std::size_t>(
        1, static_cast<std::size_t>(std::ceil(static_cast<double>(sorted.size()) * fraction)));
    double sum = 0.0;
    for (std::size_t i = 0; i < std::min(count, sorted.size()); ++i) sum += sorted[i];
    return sum / static_cast<double>(std::min(count, sorted.size()));
}

std::vector<double> slice_values(const std::vector<double>& values, double start, double end) {
    std::vector<double> result;
    if (values.empty() || end <= start) return result;
    const auto first = static_cast<std::size_t>(std::max(0.0, std::floor(start)));
    const auto last = static_cast<std::size_t>(std::max(0.0, std::ceil(end)));
    for (std::size_t i = first; i < std::min(last, values.size()); ++i) {
        result.push_back(values[i]);
    }
    return result;
}

std::string text_for_range(const std::vector<TranscriptSegment>& transcript,
                           double start, double end, std::size_t max_bytes) {
    std::string text;
    for (const auto& segment : transcript) {
        if (segment.end <= start || segment.start >= end) continue;
        if (!text.empty()) text.push_back(' ');
        text += segment.text;
        if (text.size() >= max_bytes) break;
    }
    text = trim(text);
    if (text.size() > max_bytes) text = truncate_utf8(text, max_bytes);
    return text;
}

std::string fallback_reason(const Window& window) {
    if (window.audio >= 7.0 && window.motion >= 7.0) return "яркий хайлайт";
    if (window.audio >= 7.0) return "эмоциональная реакция";
    if (window.motion >= 7.0) return "пик визуальной динамики";
    if (window.audio >= 5.5) return "живой момент с чатом";
    return "интересный момент";
}

std::string fallback_hook(const Window& window) {
    if (window.audio >= 7.0 && window.motion >= 7.0) return "ЭТО БЫЛО ЛЕГЕНДАРНО";
    if (window.audio >= 7.0) return "РЕАКЦИЯ, КОТОРУЮ ТЫ ПРОПУСТИЛ";
    if (window.motion >= 7.0) return "СМОТРИ ДО КОНЦА";
    return "ЛУЧШИЙ МОМЕНТ СТРИМА";
}

double iou(double a_start, double a_end, double b_start, double b_end) {
    const double intersection = std::max(0.0, std::min(a_end, b_end) - std::max(a_start, b_start));
    const double union_length = (a_end - a_start) + (b_end - b_start) - intersection;
    return union_length <= 0.0 ? 0.0 : intersection / union_length;
}

std::string format_score(double score) {
    return format_double(score, 1);
}

} // namespace

AnalysisResult Analyzer::analyze(const std::filesystem::path& video,
                                 const AppConfig& config,
                                 const std::filesystem::path& work_dir,
                                 ProgressFn progress,
                                 std::atomic<bool>* cancel) {
    AnalysisResult result;
    if (!ensure_directory(work_dir, &result.error)) return result;
    if (!std::filesystem::is_regular_file(video)) {
        result.error = "входное видео не найдено: " + path_to_utf8(video);
        return result;
    }

    auto cancelled = [&] { return cancel && cancel->load(); };
    if (progress) progress(0, "подготовка анализа");

    const double probed_duration = probe_media_duration(video);
    if (probed_duration > 0.0) result.duration = probed_duration;

    const auto wav_path = work_dir / "audio16k.wav";
    std::error_code ec;
    std::filesystem::remove(wav_path, ec);

    std::atomic<int> audio_percent{0};
    std::atomic<int> motion_percent{0};
    std::atomic<int> last_reported{-1};
    std::mutex progress_mutex;
    auto report_parallel = [&](const std::string& label) {
        std::lock_guard<std::mutex> lock(progress_mutex);
        const int overall = std::clamp(
            (audio_percent.load() + motion_percent.load()) * 15 / 100, 0, 30);
        if (overall != last_reported.load()) {
            last_reported.store(overall);
            if (progress) progress(overall, label);
        }
    };

    AudioAnalysis audio;
    MotionAnalysis motion;
    std::string audio_error;
    std::string motion_error;

    auto audio_future = std::async(std::launch::async, [&] {
        return analyze_audio_stream(video, config.analyzer.audio_sample_rate, wav_path,
            audio, [&](int percent, const std::string&) {
                audio_percent.store(std::clamp(percent, 0, 100));
                report_parallel("анализ аудиоэнергии");
            }, cancel, &audio_error);
    });
    auto motion_future = std::async(std::launch::async, [&] {
        return analyze_motion_stream(video, config.analyzer.motion_width,
            config.analyzer.motion_height, config.analyzer.motion_sample_fps,
            motion, [&](int percent, const std::string&) {
                motion_percent.store(std::clamp(percent, 0, 100));
                report_parallel("анализ визуальной динамики");
            }, cancel, &motion_error);
    });

    const bool audio_ok = audio_future.get();
    const bool motion_ok = motion_future.get();
    if (cancelled()) {
        result.error = "анализ отменён";
        return result;
    }
    if (!audio_ok) {
        result.warnings.push_back("аудио: " + audio_error);
        LOG_WARN("Аудиоанализ: ", audio_error);
    }
    if (!motion_ok) {
        result.error = "видеоанализ: " + motion_error;
        return result;
    }
    if (progress) progress(30, "аудио и motion готовы");

    if (audio.has_audio) {
        result.duration = std::max(result.duration, audio.duration);
    }
    if (motion.has_video) {
        result.duration = std::max(result.duration, motion.duration);
    }
    if (result.duration <= 0.0) {
        result.error = "не удалось определить длительность видео";
        return result;
    }

    // Transcribe the entire VOD exactly once (chunked internally to bound RAM).
    TranscriptionResult transcription;
    if (config.whisper.enabled && std::filesystem::is_regular_file(wav_path)) {
        if (progress) progress(30, "запуск whisper.cpp");
        transcription = WhisperEngine::transcribe(wav_path, video, config,
            [&](int percent, const std::string& label) {
                const int overall = 30 + std::clamp(percent, 0, 100) * 35 / 100;
                if (progress) progress(overall, label);
            }, cancel);
        if (transcription.ok) {
            result.transcript = transcription.segments;
            result.language = transcription.language;
            LOG_INFO("Транскрипция: ", transcription.segments.size(), " сегментов, язык ",
                     transcription.language, transcription.from_cache ? " (кэш)" : "");
        } else {
            result.warnings.push_back("whisper: " + transcription.error);
            LOG_WARN("Whisper: ", transcription.error);
        }
    } else if (config.whisper.enabled) {
        result.warnings.push_back("аудиодорожка не декодирована — субтитры и LLM-слой пропущены");
    } else {
        result.warnings.push_back("whisper отключён в config.json");
    }
    if (cancelled()) {
        result.error = "анализ отменён";
        return result;
    }
    if (progress) progress(65, "поиск окон");

    const double window_sec = std::max(5.0, config.analyzer.window_sec);
    const double step_sec = std::max(0.5, config.analyzer.step_sec);
    const double padding = std::max(0.0, config.analyzer.padding_sec);
    std::vector<Window> windows;
    const auto audio_z = zscores(audio.rms_per_sec, [](double value) {
        return std::log1p(std::max(0.0, value) * 1000.0);
    });

    std::vector<double> motion_normalized(motion.motion_per_sec.size(), 0.0);
    if (!motion.motion_per_sec.empty()) {
        const double low = percentile(motion.motion_per_sec, 0.10);
        const double high = percentile(motion.motion_per_sec, 0.95);
        const double range = std::max(1e-9, high - low);
        for (std::size_t i = 0; i < motion.motion_per_sec.size(); ++i) {
            motion_normalized[i] = std::clamp((motion.motion_per_sec[i] - low) / range, 0.0, 1.0);
        }
    }

    int window_index = 0;
    for (double start = 0.0; start < result.duration; start += step_sec) {
        const double end = std::min(start + window_sec, result.duration);
        if (end - start < std::max(5.0, config.analyzer.min_clip_sec * 0.5)) break;
        Window window;
        window.index = window_index++;
        window.start = start;
        window.end = end;

        if (audio.has_audio) {
            const auto values = slice_values(audio_z, start, end);
            const double top = top_fraction_mean(values, 0.25);
            window.audio = std::clamp(5.0 + 1.6 * top, 0.0, 10.0);
        }
        if (motion.has_video) {
            const auto values = slice_values(motion_normalized, start, end);
            window.motion = std::clamp(
                mean(values, 0, values.size()) * 10.0, 0.0, 10.0);
        }
        window.text = text_for_range(result.transcript, start, end,
                                     static_cast<std::size_t>(config.llm.max_input_chars));
        window.score = 0.5 * window.audio + 0.5 * window.motion;
        windows.push_back(std::move(window));
        if (end >= result.duration) break;
    }
    if (windows.empty()) {
        result.error = "видео слишком короткое для анализа";
        return result;
    }

    // Semantic layer. The LLM receives batches of N windows and caches each
    // window by the SHA-256 of its transcript.
    std::map<int, LlmWindowScore> llm_scores;
    LlmClient llm(config);
    bool llm_attempted = false;
    if (config.llm.enabled) {
        std::vector<Window*> candidates_for_llm;
        for (auto& window : windows) {
            if (window.text.size() >= 15) candidates_for_llm.push_back(&window);
        }
        if (config.analyzer.llm_max_windows > 0 &&
            static_cast<int>(candidates_for_llm.size()) > config.analyzer.llm_max_windows) {
            std::partial_sort(candidates_for_llm.begin(),
                candidates_for_llm.begin() + config.analyzer.llm_max_windows,
                candidates_for_llm.end(),
                [](const Window* a, const Window* b) { return a->score > b->score; });
            candidates_for_llm.resize(
                static_cast<std::size_t>(config.analyzer.llm_max_windows));
        }
        if (!candidates_for_llm.empty()) {
            llm_attempted = true;
            const int batch_size = std::clamp(config.llm.batch_size, 1, 32);
            std::size_t done = 0;
            for (std::size_t offset = 0; offset < candidates_for_llm.size();
                 offset += static_cast<std::size_t>(batch_size)) {
                if (cancelled()) {
                    result.error = "анализ отменён";
                    return result;
                }
                std::vector<LlmWindowInput> batch;
                const std::size_t end_offset = std::min(
                    candidates_for_llm.size(), offset + static_cast<std::size_t>(batch_size));
                for (std::size_t i = offset; i < end_offset; ++i) {
                    const Window* window = candidates_for_llm[i];
                    batch.push_back({window->index, window->start, window->end, window->text});
                }
                std::string llm_error;
                const auto scores = llm.score_batch(batch, &llm_error);
                for (std::size_t i = 0; i < scores.size() && i < batch.size(); ++i) {
                    if (scores[i].ok) {
                        LlmWindowScore score = scores[i];
                        score.index = batch[i].index;
                        llm_scores[score.index] = std::move(score);
                    }
                }
                if (!llm_error.empty()) {
                    result.warnings.push_back("LLM: " + llm_error);
                }
                done = end_offset;
                const int overall = 65 + static_cast<int>(
                    (static_cast<double>(done) / candidates_for_llm.size()) * 27.0);
                if (progress) progress(std::clamp(overall, 65, 92), "LLM-скоринг");
                if (!llm.enabled()) {
                    result.warnings.push_back("LLM отключён после ошибок; используется эвристика");
                    break;
                }
            }
        } else {
            result.warnings.push_back("нет распознанной речи для LLM-скоринга");
        }
    }

    // Final weighted score and candidate selection.
    double weight_sum = config.analyzer.weight_audio + config.analyzer.weight_motion;
    if (llm_attempted) weight_sum += config.analyzer.weight_llm;
    if (weight_sum <= 0.0) weight_sum = 1.0;
    for (auto& window : windows) {
        auto it = llm_scores.find(window.index);
        if (it != llm_scores.end()) {
            window.llm = it->second.score;
            window.semantic = true;
            window.reason = it->second.reason.empty() ? fallback_reason(window) : it->second.reason;
            window.hook = it->second.hook.empty() ? fallback_hook(window) : it->second.hook;
            window.score = (config.analyzer.weight_audio * window.audio +
                            config.analyzer.weight_motion * window.motion +
                            config.analyzer.weight_llm * window.llm) / weight_sum;
        } else {
            // If semantic analysis was impossible, re-normalize the available
            // layers so a 0..10 threshold remains meaningful.
            window.score = (config.analyzer.weight_audio * window.audio +
                            config.analyzer.weight_motion * window.motion) /
                           std::max(1e-9, config.analyzer.weight_audio + config.analyzer.weight_motion);
            window.reason = fallback_reason(window);
            window.hook = fallback_hook(window);
        }
        window.score = std::clamp(window.score, 0.0, 10.0);
    }

    std::vector<Window*> ranked;
    ranked.reserve(windows.size());
    for (auto& window : windows) {
        if (window.score + 1e-9 >= config.analyzer.min_score) ranked.push_back(&window);
    }
    std::sort(ranked.begin(), ranked.end(), [](const Window* a, const Window* b) {
        return a->score > b->score;
    });

    std::vector<ClipCandidate> accepted;
    std::vector<std::pair<double, double>> accepted_windows;
    for (Window* window : ranked) {
        bool overlaps = false;
        for (const auto& existing : accepted_windows) {
            if (iou(window->start, window->end, existing.first, existing.second) > 0.30) {
                overlaps = true;
                break;
            }
        }
        if (overlaps) continue;
        const double start = std::max(0.0, window->start - padding);
        const double end = std::min(result.duration, window->end + padding);
        if (end - start < config.analyzer.min_clip_sec) continue;
        ClipCandidate candidate;
        candidate.start = start;
        candidate.end = end;
        candidate.score = window->score;
        candidate.audio_score = window->audio;
        candidate.motion_score = window->motion;
        candidate.llm_score = window->llm;
        candidate.reason = window->reason;
        candidate.hook = window->hook;
        candidate.window_index = window->index;
        candidate.semantic = window->semantic;
        accepted.push_back(std::move(candidate));
        accepted_windows.emplace_back(window->start, window->end);
        if (static_cast<int>(accepted.size()) >= config.analyzer.max_clips) break;
    }

    std::sort(accepted.begin(), accepted.end(), [](const ClipCandidate& a, const ClipCandidate& b) {
        return a.score > b.score;
    });
    result.candidates = std::move(accepted);
    result.ok = !result.candidates.empty();
    if (!result.ok) {
        result.error = "не найдено моментов выше порога " + format_score(config.analyzer.min_score) +
                       " (окон: " + std::to_string(windows.size()) + ")";
    }

    LOG_INFO("Анализ завершён: ", windows.size(), " окон, ", result.candidates.size(),
             " кандидатов, LLM: ", llm_attempted ? (llm.enabled() ? "да" : "ошибка") : "нет");
    for (std::size_t i = 0; i < std::min<std::size_t>(10, result.candidates.size()); ++i) {
        const auto& clip = result.candidates[i];
        LOG_INFO("  #", i + 1, " ", format_score(clip.score), " ",
                 format_duration(clip.start), "-", format_duration(clip.end), " ",
                 clip.reason);
    }
    if (progress) progress(100, "анализ готов");
    return result;
}

std::vector<ClipCandidate> find_moments(const std::filesystem::path& video,
                                        const AppConfig& config,
                                        const std::filesystem::path& work_dir,
                                        ProgressFn progress,
                                        std::atomic<bool>* cancel,
                                        std::string* error) {
    auto result = Analyzer::analyze(video, config, work_dir, progress, cancel);
    if (error) *error = result.error;
    return result.candidates;
}

} // namespace tiktokcliper
