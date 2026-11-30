#include "webcam_enhancer.h"

#include <algorithm>
#include <cmath>
#include <regex>

#include "ffmpeg_util.h"
#include "logger.h"
#include "media.h"
#include "process_runner.h"
#include "util.h"

namespace tiktokcliper {

std::string WebcamEnhancer::fallback_filter_chain(const EnhanceConfig& config) {
    return config.filter_chain;
}

bool WebcamEnhancer::real_esrgan_available(const AppConfig& config) {
    return config.enhance.enabled && config.enhance.real_esrgan &&
           command_exists(config.binaries.real_esrgan);
}

bool WebcamEnhancer::enhance_video(const std::filesystem::path& input,
                                   const std::filesystem::path& output,
                                   const AppConfig& config,
                                   std::atomic<bool>* cancel,
                                   ProgressFn progress,
                                   std::string* error) {
    auto fail = [&](const std::string& message) {
        if (error) *error = message;
        return false;
    };
    if (!real_esrgan_available(config)) {
        return fail("real-esrgan-ncnn-vulkan не найден в PATH");
    }
    if (!std::filesystem::is_regular_file(input)) {
        return fail("вебка-сегмент не найден");
    }
    if (!ensure_directory(output.parent_path(), error)) return false;

    const auto temp = output.parent_path() / (output.stem().string() + "_esrgan_tmp");
    std::error_code ec;
    std::filesystem::remove_all(temp, ec);
    std::filesystem::create_directories(temp / "frames", ec);
    std::filesystem::create_directories(temp / "upscaled", ec);
    if (ec) return fail("не удалось создать временный каталог Real-ESRGAN");

    const double duration = probe_media_duration(input);
    const int fps = std::clamp(config.compositor.fps, 15, 60);

    // 1. Extract frames.
    std::vector<std::string> extract = {
        "-i", path_to_utf8(input),
        "-vf", "fps=" + std::to_string(fps),
        "-q:v", "2",
        path_to_utf8(temp / "frames" / "%06d.png")};
    auto extract_result = run_ffmpeg(config.binaries.ffmpeg, extract, duration, {},
                                     cancel, progress, "кадры вебки");
    if (!extract_result.ok) {
        std::filesystem::remove_all(temp, ec);
        return fail("Real-ESRGAN: извлечение кадров не удалось: " + extract_result.error);
    }

    // 2. Upscale the frame directory.
    std::vector<std::string> esrgan = {
        config.binaries.real_esrgan,
        "-i", path_to_utf8(temp / "frames"),
        "-o", path_to_utf8(temp / "upscaled"),
        "-n", "realesrgan-x4plus",
        "-s", std::to_string(std::max(2, config.enhance.upscale_factor)),
        "-f", "png"};
    ProcessOptions options;
    options.cancel = cancel;
    options.on_stdout = [&](std::string_view line) {
        static const std::regex percent_re(R"(([0-9]+(?:\.[0-9]+)?)%)");
        std::smatch match;
        const std::string text(line);
        if (progress && std::regex_search(text, match, percent_re)) {
            try {
                progress(std::clamp(static_cast<int>(std::stod(match[1].str())), 0, 80),
                         "Real-ESRGAN");
            } catch (...) {
            }
        }
    };
    options.on_stderr = options.on_stdout;
    LOG_INFO("Real-ESRGAN: апскейл кадров вебки");
    auto esrgan_result = run_process(esrgan, options);
    if (!esrgan_result.ok()) {
        std::filesystem::remove_all(temp, ec);
        return fail("Real-ESRGAN не удался: " + esrgan_result.output_tail(3000));
    }
    if (progress) progress(85, "сборка улучшенной вебки");

    // 3. Rebuild video with the original audio and the quality chain.
    std::vector<std::string> encode = {
        "-framerate", std::to_string(fps),
        "-i", path_to_utf8(temp / "upscaled" / "%06d.png"),
        "-i", path_to_utf8(input),
        "-map", "0:v:0",
        "-map", "1:a?",
        "-vf", fallback_filter_chain(config.enhance),
        "-c:v", "libx264",
        "-preset", config.clipper.preset,
        "-crf", std::to_string(config.clipper.crf),
        "-pix_fmt", "yuv420p",
        "-c:a", "aac",
        "-b:a", "192k",
        "-shortest",
        "-movflags", "+faststart",
        path_to_utf8(output)};
    auto encode_result = run_ffmpeg(config.binaries.ffmpeg, encode, duration, {},
                                    cancel, progress, "улучшенная вебка");
    std::filesystem::remove_all(temp, ec);
    if (!encode_result.ok) {
        return fail("Real-ESRGAN: сборка видео не удалась: " + encode_result.error);
    }
    if (!std::filesystem::is_regular_file(output, ec) || file_size_safe(output) == 0) {
        return fail("Real-ESRGAN: выходной файл пуст");
    }
    if (progress) progress(100, "вебка улучшена");
    return true;
}

} // namespace tiktokcliper
