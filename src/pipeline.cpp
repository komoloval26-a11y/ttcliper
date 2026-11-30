#include "pipeline.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>

#include "analyzer.h"
#include "clip_store.h"
#include "clipper.h"
#include "compositor.h"
#include "cover_gen.h"
#include "downloader.h"
#include "logger.h"
#include "process_runner.h"
#include "profile.h"
#include "subtitler.h"
#include "thread_pool.h"
#include "util.h"
#include "webcam_enhancer.h"

namespace tiktokcliper {
namespace {

struct ClipJobResult {
    bool ok = false;
    bool cancelled = false;
    std::string error;
    nlohmann::json record;
};

bool move_file(const std::filesystem::path& from,
               const std::filesystem::path& to,
               std::string* error) {
    std::error_code ec;
    if (!ensure_directory(to.parent_path(), error)) return false;
    std::filesystem::remove(to, ec);
    ec.clear();
    std::filesystem::rename(from, to, ec);
    if (!ec) return true;
    ec.clear();
    std::filesystem::copy_file(from, to, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
        if (error) {
            *error = "не удалось переместить " + path_to_utf8(from) + " -> " +
                     path_to_utf8(to) + ": " + ec.message();
        }
        return false;
    }
    std::filesystem::remove(from, ec);
    return true;
}

std::string clip_stem(int index, double score, double start) {
    std::string timestamp = format_duration(start);
    std::replace(timestamp.begin(), timestamp.end(), ':', '-');
    std::ostringstream out;
    out << "clip_" << std::setw(2) << std::setfill('0') << index
        << "_score_" << format_double(score, 1) << '_' << timestamp;
    return out.str();
}

std::filesystem::path find_webcam_source(const AppConfig& config,
                                         const std::filesystem::path& video) {
    std::error_code ec;
    if (!config.compositor.webcam_path.empty() &&
        std::filesystem::is_regular_file(config.compositor.webcam_path, ec)) {
        return config.compositor.webcam_path;
    }
    // Optional sidecar recording next to the downloaded VOD. This is useful
    // when the user records the camera separately and drops it into the same
    // work directory before starting the job.
    const auto dir = video.parent_path();
    const auto stem = video.stem().string();
    const auto extension = video.extension().string();
    const std::vector<std::string> suffixes = {
        ".webcam", "_webcam", " [webcam]", ".camera", "_camera"};
    for (const auto& suffix : suffixes) {
        const auto candidate = dir / (stem + suffix + extension);
        if (std::filesystem::is_regular_file(candidate, ec)) return candidate;
    }
    return {};
}

ClipJobResult process_clip(const ClipCandidate& candidate,
                           int index,
                           int total,
                           const AppConfig& config,
                           const DownloadResult& download,
                           const AnalysisResult& analysis,
                           const std::filesystem::path& job_dir,
                           const std::filesystem::path& output_dir,
                           const std::string& source_url,
                           const std::string& streamer,
                           const std::string& game,
                           std::atomic<bool>* cancel,
                           const std::function<void(int, const std::string&)>& report) {
    ClipJobResult result;
    auto cancelled = [&] { return cancel && cancel->load(); };
    if (cancelled()) {
        result.cancelled = true;
        result.error = "обработка клипа отменена";
        return result;
    }

    std::ostringstream folder;
    folder << std::setw(2) << std::setfill('0') << index;
    const auto clip_dir = job_dir / "clips" / folder.str();
    if (!ensure_directory(clip_dir, &result.error)) return result;

    const double duration = candidate.end - candidate.start;
    if (duration <= 0.5) {
        result.error = "слишком короткий кандидат";
        return result;
    }

    // 1. Frame-accurate source cut.
    const auto segment = clip_dir / "source_segment.mp4";
    report(2, "нарезка исходника");
    if (!Clipper::cut(download.video_path, candidate.start, candidate.end, segment, config,
                      cancel,
                      [&](int percent, const std::string& stage) {
                          report(5 + percent * 20 / 100, stage);
                      },
                      &result.error)) {
        result.cancelled = cancelled();
        return result;
    }

    // 2. Optional separate webcam recording.
    std::filesystem::path webcam_for_compose;
    std::filesystem::path webcam_source = find_webcam_source(config, download.video_path);
    bool webcam_already_enhanced = false;
    std::vector<std::string> warnings;

    if (!webcam_source.empty()) {
        const auto webcam_segment = clip_dir / "webcam_segment.mp4";
        report(25, "нарезка вебки");
        if (!Clipper::cut(webcam_source, candidate.start, candidate.end, webcam_segment, config,
                          cancel,
                          [&](int percent, const std::string& stage) {
                              report(25 + percent * 10 / 100, stage);
                          },
                          &result.error)) {
            warnings.push_back("вебка: " + result.error);
            result.error.clear();
        } else {
            webcam_for_compose = webcam_segment;
            if (config.enhance.enabled && config.enhance.real_esrgan &&
                WebcamEnhancer::real_esrgan_available(config)) {
                const auto enhanced = clip_dir / "webcam_enhanced.mp4";
                std::string enhance_error;
                report(35, "улучшение вебки Real-ESRGAN");
                if (WebcamEnhancer::enhance_video(webcam_segment, enhanced, config, cancel,
                                                  [&](int percent, const std::string& stage) {
                                                      report(35 + percent * 15 / 100, stage);
                                                  },
                                                  &enhance_error)) {
                    webcam_for_compose = enhanced;
                    webcam_already_enhanced = true;
                } else {
                    warnings.push_back("Real-ESRGAN: " + enhance_error +
                                       " — использую фильтры FFmpeg");
                }
            }
        }
    }

    // 3. Vertical 9:16 composition.
    if (cancelled()) {
        result.cancelled = true;
        result.error = "обработка клипа отменена";
        return result;
    }
    const auto vertical = clip_dir / "vertical.mp4";
    report(50, "сборка 9:16");
    std::string compose_error;
    const bool enhance_webcam = config.enhance.enabled && !webcam_already_enhanced;
    if (!Compositor::compose(segment,
                             webcam_for_compose.empty() ? nullptr : &webcam_for_compose,
                             duration, config, enhance_webcam, vertical, cancel,
                             [&](int percent, const std::string& stage) {
                                 report(50 + percent * 25 / 100, stage);
                             },
                             &compose_error)) {
        if (cancelled()) {
            result.cancelled = true;
            result.error = "сборка отменена";
            return result;
        }
        warnings.push_back("сборка 9:16: " + compose_error + " — пробую вертикальный кроп");
        AppConfig fallback = config;
        fallback.compositor.layout = "crop";
        fallback.compositor.webcam_bbox = {};
        std::string fallback_error;
        if (!Compositor::compose(segment, nullptr, duration, fallback, false, vertical, cancel,
                                 [&](int percent, const std::string& stage) {
                                     report(50 + percent * 25 / 100, stage);
                                 },
                                 &fallback_error)) {
            result.cancelled = cancelled();
            result.error = "вертикальная сборка не удалась: " + fallback_error;
            return result;
        }
    }

    // 4. Subtitles from the single full-VOD transcript.
    std::filesystem::path final_video = vertical;
    if (config.subtitles.enabled && !analysis.transcript.empty()) {
        const auto srt = clip_dir / "subtitles.srt";
        std::string srt_error;
        if (Subtitler::write_srt(analysis.transcript, candidate.start, candidate.end,
                                 config, srt, &srt_error)) {
            const auto burned = clip_dir / "subtitled.mp4";
            std::string burn_error;
            report(76, "вжигание субтитров");
            if (Subtitler::burn(vertical, srt, config, burned, cancel,
                                [&](int percent, const std::string& stage) {
                                    report(76 + percent * 14 / 100, stage);
                                },
                                &burn_error)) {
                final_video = burned;
            } else {
                warnings.push_back("субтитры: " + burn_error + " — клип без субтитров");
            }
        } else {
            warnings.push_back("субтитры: " + srt_error);
        }
    } else if (config.subtitles.enabled) {
        warnings.push_back("нет распознанной речи — клип без субтитров");
    } else {
        warnings.push_back("субтитры отключены в config.json");
    }

    if (cancelled()) {
        result.cancelled = true;
        result.error = "обработка клипа отменена";
        return result;
    }

    // 5. Cover and final placement in output/.
    const std::string stem = clip_stem(index, candidate.score, candidate.start);
    const std::string output_name = stem + ".mp4";
    std::string cover_name;

    if (config.cover.enabled) {
        const auto cover_work = clip_dir / "cover.png";
        report(92, "обложка 3:4");
        std::string cover_error;
        if (CoverGenerator::generate(final_video, cover_work, candidate.score, candidate.hook,
                                     streamer, config, cancel, &cover_error)) {
            cover_name = stem + "_cover.png";
            std::string move_error;
            if (!move_file(cover_work, output_dir / cover_name, &move_error)) {
                warnings.push_back("обложка: " + move_error);
                cover_name.clear();
            }
        } else {
            warnings.push_back("обложка: " + cover_error);
        }
    }

    report(97, "публикация клипа");
    const auto output_path = output_dir / output_name;
    std::string move_error;
    if (!move_file(final_video, output_path, &move_error)) {
        result.error = move_error;
        return result;
    }
    if (file_size_safe(output_path) == 0) {
        result.error = "итоговый файл клипа пуст";
        return result;
    }

    nlohmann::json record;
    record["title"] = candidate.hook.empty() ? "Лучший момент стрима" : candidate.hook;
    record["hook"] = candidate.hook;
    record["reason"] = candidate.reason;
    record["score"] = std::round(candidate.score * 10.0) / 10.0;
    record["audio_score"] = std::round(candidate.audio_score * 10.0) / 10.0;
    record["motion_score"] = std::round(candidate.motion_score * 10.0) / 10.0;
    record["llm_score"] = std::round(candidate.llm_score * 10.0) / 10.0;
    record["start"] = std::round(candidate.start * 100.0) / 100.0;
    record["end"] = std::round(candidate.end * 100.0) / 100.0;
    record["duration"] = std::round(duration * 100.0) / 100.0;
    record["source_url"] = source_url;
    record["source_title"] = download.meta.value("title", download.video_path.stem().string());
    record["streamer"] = streamer;
    record["game"] = game;
    record["language"] = analysis.language;
    record["semantic"] = candidate.semantic;
    record["width"] = config.compositor.width;
    record["height"] = config.compositor.height;
    record["file"] = output_name;
    if (!cover_name.empty()) record["cover"] = cover_name;
    record["file_size"] = file_size_safe(output_path);
    record["warnings"] = warnings;
    result.record = std::move(record);
    result.ok = true;
    report(100, "готово");
    LOG_INFO("Клип ", index, "/", total, " готов: ", output_name, " (",
             format_double(candidate.score, 1), ")");
    return result;
}

} // namespace

PipelineResult Pipeline::run(const std::string& url,
                             const AppConfig& config,
                             const std::string& job_id,
                             ClipStore& store,
                             Profile& profile,
                             PipelineProgressFn progress,
                             std::atomic<bool>* cancel) {
    PipelineResult result;
    auto report = [&](int percent, const std::string& stage, const std::string& detail) {
        if (progress) progress(std::clamp(percent, 0, 100), stage, detail);
    };
    auto cancelled = [&] { return cancel && cancel->load(); };

    std::string normalized = normalize_video_url(url);
    if (normalized.empty()) normalized = url;
    const auto job_dir = config.paths.work / ("job_" + job_id);
    if (!ensure_directory(job_dir, &result.error)) return result;
    if (!ensure_directory(config.paths.output, &result.error)) return result;

    if (progress) report(0, "Подготовка", "проверка окружения");
    if (!command_exists(config.binaries.yt_dlp)) {
        result.error = "yt-dlp не найден. Установите бинарник и добавьте его в PATH "
                       "(или укажите binaries.yt_dlp в config.json)";
        return result;
    }
    if (!command_exists(config.binaries.ffmpeg)) {
        result.error = "ffmpeg не найден. Установите FFmpeg и добавьте его в PATH "
                       "(или укажите binaries.ffmpeg в config.json)";
        return result;
    }

    // 1. Download.
    report(1, "Скачивание", "запуск yt-dlp");
    const auto source_dir = job_dir / "source";
    DownloadResult download_result = download(normalized, source_dir, config,
        [&](int percent, const std::string& message) {
            report(1 + percent * 14 / 100, "Скачивание", message);
        }, cancel);
    if (download_result.cancelled) {
        result.cancelled = true;
        result.error = "скачивание отменено";
        return result;
    }
    if (!download_result.ok) {
        result.error = download_result.error.empty() ? "не удалось скачать видео"
                                                     : download_result.error;
        return result;
    }
    result.meta["source_title"] = download_result.meta.value("title", "");
    result.meta["source_url"] = normalized;
    result.meta["video_path"] = path_to_utf8(download_result.video_path);
    result.meta["clips"] = nlohmann::json::array();
    LOG_INFO("Источник: ", result.meta["source_title"].get<std::string>(), " (",
             human_bytes(file_size_safe(download_result.video_path)), ")");

    // 2. Analyze the whole VOD once.
    report(15, "Анализ", "аудио, движение, whisper");
    const auto analysis_dir = job_dir / "analysis";
    AnalysisResult analysis = Analyzer::analyze(download_result.video_path, config, analysis_dir,
        [&](int percent, const std::string& stage) {
            report(15 + percent * 35 / 100, "Анализ", stage);
        }, cancel);
    for (const auto& warning : analysis.warnings) {
        result.warnings.push_back(warning);
        LOG_WARN("Анализ: ", warning);
    }
    if (cancelled()) {
        result.cancelled = true;
        result.error = "анализ отменён";
        return result;
    }
    if (!analysis.ok) {
        result.error = analysis.error.empty() ? "анализ не нашёл подходящих моментов"
                                              : analysis.error;
        return result;
    }
    result.meta["duration"] = analysis.duration;
    result.meta["candidates"] = static_cast<int>(analysis.candidates.size());
    result.meta["language"] = analysis.language;

    const std::string streamer = download_result.meta.value("uploader", "");
    const std::string game = download_result.meta.value("game", "");
    const int total = static_cast<int>(analysis.candidates.size());
    report(50, "Клипы", "найдено моментов: " + std::to_string(total));

    // 3. Cut/compose/subtitle/cover all clips in parallel.
    const unsigned concurrency = std::max(1u, std::thread::hardware_concurrency());
    ThreadPool pool(concurrency);
    std::atomic<int> completed{0};
    std::vector<std::future<ClipJobResult>> futures;
    futures.reserve(analysis.candidates.size());

    for (int i = 0; i < total; ++i) {
        const ClipCandidate candidate = analysis.candidates[static_cast<std::size_t>(i)];
        const int index = i + 1;
        futures.push_back(pool.enqueue([&, candidate, index]() {
            auto clip_report = [&](int percent, const std::string& stage) {
                const int base = 50 + static_cast<int>(
                    (static_cast<double>(completed.load()) +
                     static_cast<double>(std::clamp(percent, 0, 100)) / 100.0) *
                    45.0 / static_cast<double>(std::max(1, total)));
                report(std::clamp(base, 50, 95), "Клип " + std::to_string(index) +
                       "/" + std::to_string(total), stage);
            };
            ClipJobResult clip_result = process_clip(candidate, index, total, config,
                download_result, analysis, job_dir, config.paths.output, normalized, streamer,
                game, cancel, clip_report);
            completed.fetch_add(1);
            return clip_result;
        }));
    }

    int failed = 0;
    for (int i = 0; i < total; ++i) {
        ClipJobResult clip = futures[static_cast<std::size_t>(i)].get();
        if (clip.cancelled) {
            result.cancelled = true;
        }
        if (!clip.ok) {
            ++failed;
            const std::string warning = "клип " + std::to_string(i + 1) + ": " +
                                        (clip.error.empty() ? "неизвестная ошибка" : clip.error);
            result.warnings.push_back(warning);
            LOG_WARN(warning);
            continue;
        }
        auto stored = store.add(clip.record);
        profile.add_clip(stored);
        ++result.clips_created;
        result.meta["clips"].push_back(stored);
    }

    if (cancelled()) result.cancelled = true;
    if (result.cancelled) {
        result.error = "обработка отменена";
        result.ok = false;
        return result;
    }
    if (result.clips_created == 0) {
        result.error = "ни один клип не удалось создать";
        if (!result.warnings.empty()) {
            result.error += ": " + result.warnings.front();
        }
        return result;
    }

    result.ok = true;
    report(100, "Готово", "создано клипов: " + std::to_string(result.clips_created) +
           (failed > 0 ? ", ошибок: " + std::to_string(failed) : ""));
    LOG_INFO("Пайплайн завершён: ", result.clips_created, " клипов, ошибок ", failed);
    return result;
}

} // namespace tiktokcliper
