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
        if (has_webcam) layout = "stack";
        else if (has_bbox) layout = "overlay";
        else layout = "crop";
    }
    if ((layout == "stack" || layout == "overlay") && !has_webcam && !has_bbox) {
        LOG_WARN("Для layout=", layout, " нет вебки/bbox, использую вертикальный кроп");
        layout = "crop";
    }
    if (!ensure_directory(output.parent_path(), error)) return false;
    std::error_code ec;
    std::filesystem::remove(output, ec);

    const int width = config.compositor.width;
    const int height = config.compositor.height;
    const int game_height = config.compositor.game_height;
    const int cam_height = config.compositor.webcam_height;
    const int overlay_size = std::max(240, (std::min(width, height) / 2) & ~1);
    const std::string enhance = enhance_webcam && config.enhance.enabled
        ? clean_filter(config.enhance.filter_chain)
        : std::string{};

    std::ostringstream filters;
    bool needs_split = !has_webcam && has_bbox && layout != "crop";
    if (needs_split) {
        filters << "[0:v]split=2[gsrc][csrc];";
    }

    // Gameplay branch.
    if (layout == "stack") {
        filters << (needs_split ? "[gsrc]" : "[0:v]")
                << scale_crop(width, game_height) << "[game];";
    } else if (layout == "overlay" || layout == "crop") {
        filters << (needs_split ? "[gsrc]" : "[0:v]")
                << scale_crop(width, height) << "[game];";
    }

    // Webcam branch.
    if (layout == "stack" || layout == "overlay") {
        const std::string source = has_webcam ? "[1:v]" : "[csrc]";
        filters << source;
        if (!has_webcam && has_bbox) {
            filters << bbox_crop(config.compositor.webcam_bbox) << ',';
        }
        if (!enhance.empty()) filters << enhance << ',';
        if (layout == "stack") {
            filters << scale_crop(width, cam_height) << "[cam];";
        } else {
            filters << scale_crop(overlay_size, overlay_size) << "[cam];";
        }
    }

    // Final composition.
    if (layout == "stack") {
        if (config.compositor.webcam_position == "top") {
            filters << "[cam][game]vstack=inputs=2[v]";
        } else {
            filters << "[game][cam]vstack=inputs=2[v]";
        }
    } else if (layout == "overlay") {
        const int margin = 32;
        const bool top = config.compositor.webcam_position == "top";
        const int y = top ? margin : height - overlay_size - margin;
        filters << "[game][cam]overlay=" << (width - overlay_size - margin) << ':' << y
                << ":format=auto[v]";
    } else {
        // The crop branch already produced [game]; make it the final label.
        filters.str("");
        filters << "[0:v]" << scale_crop(width, height) << "[v]";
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
    LOG_INFO("Сборка 9:16 (", layout, "): ", format_duration(duration));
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
