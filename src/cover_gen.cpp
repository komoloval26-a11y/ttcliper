#include "cover_gen.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/videoio.hpp>

#include "logger.h"
#include "text_render.h"
#include "util.h"

namespace tiktokcliper {
namespace {

cv::Mat fit_cover(const cv::Mat& source, int width, int height) {
    if (source.empty()) return cv::Mat(height, width, CV_8UC3, cv::Scalar(20, 18, 28));
    const double scale = std::max(
        static_cast<double>(width) / source.cols,
        static_cast<double>(height) / source.rows);
    const int scaled_w = std::max(width, static_cast<int>(std::ceil(source.cols * scale)));
    const int scaled_h = std::max(height, static_cast<int>(std::ceil(source.rows * scale)));
    cv::Mat resized;
    cv::resize(source, resized, cv::Size(scaled_w, scaled_h), 0, 0, cv::INTER_LANCZOS4);
    const int x = std::max(0, (scaled_w - width) / 2);
    const int y = std::max(0, (scaled_h - height) / 2);
    return resized(cv::Rect(x, y, width, height)).clone();
}

cv::Mat gradient_template(int width, int height) {
    cv::Mat image(height, width, CV_8UC3);
    const cv::Scalar top(42, 18, 26);
    const cv::Scalar bottom(12, 8, 20);
    for (int y = 0; y < height; ++y) {
        const double t = static_cast<double>(y) / std::max(1, height - 1);
        cv::Scalar color;
        for (int c = 0; c < 3; ++c) color[c] = top[c] * (1.0 - t) + bottom[c] * t;
        image.row(y).setTo(color);
    }
    cv::circle(image, {width - 120, 120}, 260, cv::Scalar(28, 220, 220), -1, cv::LINE_AA);
    cv::circle(image, {80, height - 220}, 300, cv::Scalar(190, 35, 170), -1, cv::LINE_AA);
    cv::rectangle(image, {0, 0, width, height}, cv::Scalar(8, 8, 12), 8);
    return image;
}

cv::Mat load_template(const AppConfig& config) {
    cv::Mat image = cv::imread(path_to_utf8(config.cover.template_path), cv::IMREAD_COLOR);
    if (image.empty()) {
        LOG_WARN("Шаблон обложки не найден: ", path_to_utf8(config.cover.template_path),
                 " — использую процедурный фон");
        return gradient_template(config.cover.width, config.cover.height);
    }
    if (image.cols != config.cover.width || image.rows != config.cover.height) {
        cv::resize(image, image, cv::Size(config.cover.width, config.cover.height),
                   0, 0, cv::INTER_LANCZOS4);
    }
    return image;
}

struct FrameChoice {
    cv::Mat frame;
    double sharpness = 0.0;
};

FrameChoice pick_best_frame(const std::filesystem::path& video, std::atomic<bool>* cancel) {
    FrameChoice best;
    cv::VideoCapture capture(path_to_utf8(video));
    if (!capture.isOpened()) {
        LOG_WARN("Не удалось открыть клип для обложки: ", path_to_utf8(video));
        return best;
    }
    const double frame_count = capture.get(cv::CAP_PROP_FRAME_COUNT);
    std::vector<double> positions;
    if (frame_count > 4) {
        for (int i = 1; i <= 12; ++i) {
            positions.push_back(frame_count * (0.06 + 0.82 * i / 13.0));
        }
    } else {
        positions = {0.15, 0.35, 0.55, 0.75, 0.90};
    }

    for (double position : positions) {
        if (cancel && cancel->load()) break;
        if (frame_count > 4) {
            capture.set(cv::CAP_PROP_POS_FRAMES, position);
        } else {
            const double fps = std::max(1.0, capture.get(cv::CAP_PROP_FPS));
            capture.set(cv::CAP_PROP_POS_MSEC, position * 1000.0 / fps);
        }
        cv::Mat frame;
        if (!capture.read(frame) || frame.empty()) continue;
        cv::Mat gray;
        cv::cvtColor(frame, gray, cv::COLOR_BGR2GRAY);
        cv::Mat laplacian;
        cv::Laplacian(gray, laplacian, CV_64F);
        cv::Scalar mean;
        cv::Scalar stddev;
        cv::meanStdDev(laplacian, mean, stddev);
        const double sharpness = stddev[0] * stddev[0];
        if (best.frame.empty() || sharpness > best.sharpness) {
            best.frame = frame.clone();
            best.sharpness = sharpness;
        }
    }
    if (best.frame.empty()) {
        capture.set(cv::CAP_PROP_POS_FRAMES, 0);
        capture.read(best.frame);
    }
    return best;
}

void darken_gradient(cv::Mat& image, int top, int bottom, double max_alpha) {
    for (int y = std::max(0, top); y < std::min(image.rows, bottom); ++y) {
        const double t = static_cast<double>(y - top) / std::max(1, bottom - top - 1);
        const double alpha = std::clamp(max_alpha * t, 0.0, 0.95);
        cv::Mat roi = image.row(y);
        cv::Mat overlay(roi.size(), roi.type(), cv::Scalar(0, 0, 0));
        cv::addWeighted(roi, 1.0 - alpha, overlay, alpha, 0.0, roi);
    }
}

void draw_fallback_text(cv::Mat& image, const std::string& text, int x, int y,
                        double scale, const cv::Scalar& color) {
    cv::putText(image, text, {x, y}, cv::FONT_HERSHEY_DUPLEX, scale, cv::Scalar(0, 0, 0),
                6, cv::LINE_AA);
    cv::putText(image, text, {x, y}, cv::FONT_HERSHEY_DUPLEX, scale, color,
                2, cv::LINE_AA);
}

std::string safe_ascii(std::string_view text) {
    std::string result;
    for (unsigned char c : text) {
        result.push_back(c >= 32 && c < 127 ? static_cast<char>(c) : ' ');
    }
    return result;
}

} // namespace

bool CoverGenerator::generate(const std::filesystem::path& clip_video,
                              const std::filesystem::path& output_png,
                              double score,
                              const std::string& hook,
                              const std::string& streamer,
                              const AppConfig& config,
                              std::atomic<bool>* cancel,
                              std::string* error) {
    if (!ensure_directory(output_png.parent_path(), error)) return false;
    cv::Mat image = load_template(config);
    const int width = image.cols;
    const int height = image.rows;
    const int image_height = std::min(height - 280, width);

    FrameChoice choice = pick_best_frame(clip_video, cancel);
    cv::Mat cover = fit_cover(choice.frame, width, image_height);
    if (!cover.empty()) {
        cover.copyTo(image(cv::Rect(0, 0, width, image_height)));
    } else {
        cv::Mat fallback = gradient_template(width, image_height);
        fallback.copyTo(image(cv::Rect(0, 0, width, image_height)));
    }

    // TikTok-style readability gradient at the bottom.
    darken_gradient(image, image_height - 260, height, 0.88);
    darken_gradient(image, 0, 230, 0.45);

    const auto font_path = find_font_file({config.cover.font_file,
                                           config.subtitles.font_file,
                                           config.paths.fonts / "Montserrat-Bold.ttf",
                                           config.paths.fonts / "DejaVuSans-Bold.ttf"});
    FreeTypeFont title_font;
    FreeTypeFont small_font;
    const bool have_font = !font_path.empty() &&
        title_font.load(font_path, std::max(48, width / 13)) &&
        small_font.load(font_path, std::max(28, width / 30));

    // Score badge (top right).
    const std::string score_text = format_double(score, 1) + " / 10";
    const int badge_w = std::max(230, width / 4);
    const int badge_h = 92;
    cv::rectangle(image, {width - badge_w - 42, 42, badge_w, badge_h},
                  cv::Scalar(90, 40, 210), cv::FILLED, cv::LINE_AA);
    if (have_font) {
        small_font.draw_block(image, score_text, width - badge_w / 2 - 42, 57,
                              badge_w - 24, cv::Scalar(255, 255, 255), 2, 0, 0.0);
    } else {
        draw_fallback_text(image, safe_ascii(score_text), width - badge_w - 10, 105,
                           1.1, cv::Scalar(255, 255, 255));
    }

    const std::string badge = "TIKTOK CLIP";
    cv::rectangle(image, {42, 42, 260, 62}, cv::Scalar(30, 30, 34), cv::FILLED, cv::LINE_AA);
    if (have_font) {
        small_font.draw_block(image, badge, 172, 54, 220,
                              cv::Scalar(255, 255, 255), 1, 0, 0.0);
    } else {
        draw_fallback_text(image, badge, 58, 86, 0.9, cv::Scalar(255, 255, 255));
    }

    const std::string title = hook.empty() ? "ЛУЧШИЙ МОМЕНТ" : hook;
    if (have_font) {
        const int title_y = image_height - 20;
        const int title_h = title_font.draw_block(image, title, width / 2, title_y,
            width - 120, cv::Scalar(255, 255, 255), 4, 3, 0.8);
        const int name_y = std::min(height - 48, title_y + std::max(110, title_h + 28));
        std::string name = streamer.empty() ? config.profile.tiktok_nick : streamer;
        if (!name.empty() && name.front() != '@') name = "@" + name;
        small_font.draw_block(image, name, width / 2, name_y, width - 120,
                              cv::Scalar(80, 240, 240), 2, 1, 0.6);
    } else {
        draw_fallback_text(image, safe_ascii(title), 55, image_height + 70, 1.8,
                           cv::Scalar(255, 255, 255));
        std::string name = streamer.empty() ? config.profile.tiktok_nick : streamer;
        draw_fallback_text(image, safe_ascii(name), 55, height - 48, 1.0,
                           cv::Scalar(80, 240, 240));
    }

    // Accent bars, a small nod to the TikTok palette.
    cv::rectangle(image, {42, height - 28, 160, 6}, cv::Scalar(230, 220, 40), cv::FILLED);
    cv::rectangle(image, {212, height - 28, 110, 6}, cv::Scalar(190, 35, 170), cv::FILLED);

    if (!cv::imwrite(path_to_utf8(output_png), image)) {
        if (error) *error = "OpenCV не смог сохранить обложку: " + path_to_utf8(output_png);
        return false;
    }
    LOG_INFO("Обложка: ", path_to_utf8(output_png), " (sharpness ",
             format_double(choice.sharpness, 1), ")");
    return true;
}

} // namespace tiktokcliper
