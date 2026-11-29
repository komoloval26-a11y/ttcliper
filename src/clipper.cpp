#include "clipper.h"

#include <cmath>

#include "ffmpeg_util.h"
#include "logger.h"
#include "media.h"
#include "util.h"

namespace tiktokcliper {

bool Clipper::cut(const std::filesystem::path& input,
                  double start,
                  double end,
                  const std::filesystem::path& output,
                  const AppConfig& config,
                  std::atomic<bool>* cancel,
                  ProgressFn progress,
                  std::string* error) {
    auto fail = [&](const std::string& message) {
        if (error) *error = message;
        return false;
    };
    if (!std::filesystem::is_regular_file(input)) {
        return fail("исходное видео не найдено: " + path_to_utf8(input));
    }
    if (end <= start) return fail("некорректные границы клипа");
    if (!ensure_directory(output.parent_path(), error)) return false;
    std::error_code ec;
    std::filesystem::remove(output, ec);

    const double duration = end - start;
    const std::string start_arg = ffmpeg_time_arg(start);
    const std::string duration_arg = ffmpeg_time_arg(duration);

    std::vector<std::string> remux_args = {
        "-ss", start_arg,
        "-i", path_to_utf8(input),
        "-t", duration_arg,
        "-map", "0:v:0",
        "-map", "0:a?",
        "-c", "copy",
        "-avoid_negative_ts", "make_zero",
        "-movflags", "+faststart",
        path_to_utf8(output)};
    LOG_INFO("Нарезка (remux): ", format_duration(start), "-", format_duration(end));
    auto remux = run_ffmpeg(config.binaries.ffmpeg, remux_args, duration, {},
                            cancel, progress, "нарезка");
    if (remux.cancelled) return fail("нарезка отменена");

    bool need_fallback = !remux.ok;
    if (!need_fallback) {
        const double actual = probe_media_duration(output);
        if (actual <= 0.0 || actual < duration * 0.55) {
            need_fallback = true;
        }
    }
    if (!need_fallback) {
        if (progress) progress(100, "нарезка готова");
        return true;
    }

    LOG_WARN("Stream-copy нарезка не удалась/неточна, re-encode fallback: ",
             remux.error.empty() ? "несовпадение длительности" : remux.error);
    if (!config.clipper.reencode_fallback) {
        return fail("remux не удался, re-encode отключён: " + remux.error);
    }
    std::filesystem::remove(output, ec);

    std::vector<std::string> encode_args = {
        "-ss", start_arg,
        "-i", path_to_utf8(input),
        "-t", duration_arg,
        "-map", "0:v:0",
        "-map", "0:a?",
        "-vf", "scale=trunc(iw/2)*2:trunc(ih/2)*2",
        "-c:v", "libx264",
        "-preset", config.clipper.preset,
        "-crf", std::to_string(config.clipper.crf),
        "-pix_fmt", "yuv420p",
        "-c:a", "aac",
        "-b:a", "192k",
        "-movflags", "+faststart",
        path_to_utf8(output)};
    auto encoded = run_ffmpeg(config.binaries.ffmpeg, encode_args, duration, {},
                              cancel, progress, "нарезка");
    if (encoded.cancelled) return fail("нарезка отменена");
    if (!encoded.ok) {
        return fail("ffmpeg не смог нарезать клип: " + encoded.error);
    }
    if (!std::filesystem::is_regular_file(output, ec) || file_size_safe(output) == 0) {
        return fail("ffmpeg не создал файл клипа");
    }
    if (progress) progress(100, "нарезка готова");
    return true;
}

} // namespace tiktokcliper
