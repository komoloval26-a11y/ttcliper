#include "compositor.h"

#include <algorithm>
#include <sstream>

#include "ffmpeg_util.h"
#include "logger.h"
#include "util.h"

namespace tiktokcliper {
namespace {

std::string scale_crop(int width, int height) {
    std::ostringstream out;
    out << "scale=" << width << ':' << height
        << ":force_original_aspect_ratio=increase,crop=" << width << ':' << height
        << ",setsar=1";
    return out.str();
}

std::string clean_filter(std::string filter) {
    filter = replace_all(filter, " ", "");
    filter = replace_all(filter, "\r", "");
    filter = replace_all(filter, "\n", "");
    return filter;
}

std::string bbox_crop(const NormalizedRect& bbox) {
    std::ostringstream out;
    out << "crop=iw*" << format_double(bbox.w, 5) << ":ih*" << format_double(bbox.h, 5)
        << ":iw*" << format_double(bbox.x, 5) << ":ih*" << format_double(bbox.y, 5);
    return out.str();
}

bool is_stack_layout(const std::string& layout) {
    return layout == "zalipalka" || layout == "stack";
}

bool ffmpeg_has_filter(const std::string& ffmpeg, const std::string& filter) {
    tiktokcliper::ProcessOptions opts;
    opts.timeout_sec = 10;
    const auto result = tiktokcliper::run_process({ffmpeg, "-hide_banner", "-filters"}, opts);
    if (!result.ok()) return false;
    const std::string output = result.stdout_text + result.stderr_text;
    return output.find(filter) != std::string::npos;
}

} // namespace

bool Compositor::compose(const std::filesystem::path& gameplay,
                         const std::filesystem::path* webcam,
                         double duration,
                         const AppConfig& config,
                         bool enhance_webcam,
                         const std::filesystem::path& output,
                         std::atomic<bool>* cancel,
                         ProgressFn progress,
                         std::string* error) {
    auto fail = [&](const std::string& message) {
        if (error) *error = message;
        return false;
    };
    if (!std::filesystem::is_regular_file(gameplay)) {
        return fail("геймплей-сегмент не найден: " + path_to_utf8(gameplay));
    }

    const bool has_webcam = webcam && std::filesystem::is_regular_file(*webcam);
    const bool has_bbox = config.compositor.webcam_bbox.valid;

    std::string layout = config.compositor.layout;
    if (layout == "auto") {
        if (has_webcam || has_bbox) layout = "zalipalka";
        else layout = "crop";
    }
    // Backwards compatibility: stack == zalipalka.
    if (layout == "stack") layout = "zalipalka";
    if (is_stack_layout(layout) && !has_webcam && !has_bbox) {
        LOG_WARN("Для layout=", layout, " нет вебки/bbox, использую вертикальный кроп");
        layout = "crop";
    }
    if (layout == "overlay" && !has_webcam && !has_bbox) {
        LOG_WARN("Для layout=overlay нет вебки/bbox, использую вертикальный кроп");
        layout = "crop";
    }

    if (!ensure_directory(output.parent_path(), error)) return false;
    std::error_code ec;
    std::filesystem::remove(output, ec);

    const int width = config.compositor.width;
    const int height = config.compositor.height;

    int cam_height = std::max(2, config.compositor.webcam_height);
    int game_height = std::max(2, config.compositor.game_height);
    if (is_stack_layout(layout)) {
        // Strict reference: total 1920; webcam top 30% = 576; gameplay bottom 70% = 1344.
        // If width/height changed, keep 30/70 split; explicit heights are honored when totals match.
        if (cam_height + game_height != height) {
            const int default_cam = 576, default_game = 1344;
            if (height == 1920 && cam_height == default_cam && game_height == default_game) {
                // keep
            } else {
                cam_height = std::max(2, height * 30 / 100);
                game_height = height - cam_height;
                // Prefer requested heights if they sum correctly.
                if (config.compositor.webcam_height + config.compositor.game_height == height) {
                    cam_height = config.compositor.webcam_height;
                    game_height = config.compositor.game_height;
                }
            }
        }
    }

    const int overlay_size = std::max(240, (std::min(width, height) / 2) & ~1);
    const int corner_radius = std::max(0, config.compositor.corner_radius);
    const std::string enhance = enhance_webcam && config.enhance.enabled
        ? clean_filter(config.enhance.filter_chain)
        : std::string{};

    std::ostringstream filters;
    const bool needs_split = !has_webcam && has_bbox && !is_stack_layout(layout) && layout != "crop";

    if (needs_split) {
        filters << "[0:v]split=2[gsrc][csrc];";
    }

    // Gameplay branch.
    if (is_stack_layout(layout)) {
        filters << (needs_split ? "[gsrc]" : "[0:v]")
                << scale_crop(width, game_height) << "[game];";
    } else if (layout == "overlay" || layout == "crop") {
        filters << (needs_split ? "[gsrc]" : "[0:v]")
                << scale_crop(width, height) << "[game];";
    }

    // Webcam branch. `zalipalka`: [cam] first, so it is TOP 576; [game] second, BOTTOM 1344.
    if (is_stack_layout(layout) || layout == "overlay") {
        const std::string source = has_webcam ? "[1:v]" : "[csrc]";
        filters << source;
        if (!has_webcam && has_bbox) {
            filters << bbox_crop(config.compositor.webcam_bbox) << ',';
        }
        if (!enhance.empty()) filters << enhance << ',';
        if (is_stack_layout(layout)) {
            filters << scale_crop(width, cam_height) << ",format=rgba";
            if (config.compositor.rounded_corners && corner_radius > 0) {
                if (ffmpeg_has_filter(config.binaries.ffmpeg, "roundedcorners")) {
                    filters << ",roundedcorners=radius=" << corner_radius;
                } else {
                    // No external assets; plain RGBA fallback. `shadow=true` is accepted
                    // for webcam-shadow builds; current system FFmpeg keeps unrounded cam.
                    LOG_DEBUG("FFmpeg roundedcorners unavailable; using plain RGBA webcam");
                }
            }
            filters << "[cam];";
        } else {
            filters << scale_crop(overlay_size, overlay_size) << "[cam];";
        }
    }

    // Final composition.
    if (is_stack_layout(layout)) {
        const bool webcam_top = config.compositor.webcam_position != "bottom";
        if (webcam_top) filters << "[cam][game]vstack=inputs=2[stack];";
        else filters << "[game][cam]vstack=inputs=2[stack];";
        // Subtitles are normally burned after composition by Subtitler::burn (libass).
        // This label remains `[v]`; for direct use, append `subtitles=...:force_style=...` before `[v]`.
        filters << "[stack]format=yuv420p[v]";
    } else if (layout == "overlay") {
        const int margin = 32;
        const bool top = config.compositor.webcam_position == "top";
        const int y = top ? margin : height - overlay_size - margin;
        filters << "[game][cam]overlay=" << (width - overlay_size - margin) << ':' << y
                << ":format=auto[stack];[stack]format=yuv420p[v];";
    } else {
        filters << "[0:v]" << scale_crop(width, height) << ",format=yuv420p[v]";
    }

    std::vector<std::string> args = {"-i", path_to_utf8(gameplay)};
    if (has_webcam) {
        args.insert(args.end(), {"-i", path_to_utf8(*webcam)});
    }
    args.insert(args.end(), {
        "-filter_complex", filters.str(),
        "-map", "[v]",
        "-map", "0:a?",
        "-t", ffmpeg_time_arg(duration),
        "-r", std::to_string(config.compositor.fps),
        "-c:v", "libx264",
        "-preset", "veryfast",
        "-crf", std::to_string(config.clipper.crf),
        "-pix_fmt", "yuv420p",
        "-c:a", "aac",
        "-b:a", "192k",
        "-movflags", "+faststart",
        path_to_utf8(output)});

    LOG_DEBUG("compositor filter: ", filters.str());
    LOG_INFO("Сборка 9:16 (", layout, "): webcam=", cam_height, " game=", game_height, " ",
             format_duration(duration));
    auto ffmpeg = run_ffmpeg(config.binaries.ffmpeg, args, duration, {},
                             cancel, progress, "сборка 9:16");
    if (ffmpeg.cancelled) return fail("сборка отменена");
    if (!ffmpeg.ok) {
        return fail("ffmpeg не смог собрать вертикальный клип: " + ffmpeg.error);
    }
    if (!std::filesystem::is_regular_file(output, ec) || file_size_safe(output) == 0) {
        return fail("ffmpeg не создал вертикальный клип");
    }
    if (progress) progress(100, "вертикальный клип готов");
    return true;
}

} // namespace tiktokcliper
