#include "ffmpeg_util.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <sstream>

#include "util.h"

namespace tiktokcliper {
namespace {

double parse_clock(std::string_view value) {
    // HH:MM:SS.microseconds or MM:SS.microseconds
    const auto parts = split(value, ':');
    if (parts.empty()) return 0.0;
    double seconds = 0.0;
    for (const auto& part : parts) {
        const std::string text = part;
        char* end = nullptr;
        const double number = std::strtod(text.c_str(), &end);
        if (end == text.c_str()) return 0.0;
        seconds = seconds * 60.0 + number;
    }
    return seconds;
}

double parse_progress_line(std::string_view line) {
    const std::string text(line);
    auto value_after = [&](std::string_view key) -> std::optional<std::string> {
        const auto position = text.find(key);
        if (position == std::string::npos) return std::nullopt;
        const auto start = position + key.size();
        const auto end = text.find_first_of("\r\n", start);
        return text.substr(start, end == std::string::npos ? std::string::npos : end - start);
    };
    if (auto us = value_after("out_time_us=")) {
        char* end = nullptr;
        const long long value = std::strtoll(us->c_str(), &end, 10);
        if (end != us->c_str()) return static_cast<double>(value) / 1'000'000.0;
    }
    if (auto ms = value_after("out_time_ms=")) {
        char* end = nullptr;
        const long long value = std::strtoll(ms->c_str(), &end, 10);
        if (end != ms->c_str()) {
            // FFmpeg historically calls this field milliseconds but writes
            // microseconds; both current and old builds are covered.
            return static_cast<double>(value) / 1'000'000.0;
        }
    }
    if (auto clock = value_after("out_time=")) {
        return parse_clock(*clock);
    }
    return -1.0;
}

} // namespace

std::string ffmpeg_time_arg(double seconds) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(3) << std::max(0.0, seconds);
    return out.str();
}

FfmpegRunResult run_ffmpeg(const std::string& ffmpeg,
                           const std::vector<std::string>& arguments,
                           double expected_duration_sec,
                           const std::filesystem::path& cwd,
                           std::atomic<bool>* cancel,
                           ProgressFn progress,
                           const std::string& stage) {
    FfmpegRunResult result;
    std::vector<std::string> args = {
        ffmpeg, "-hide_banner", "-nostdin", "-y",
        "-progress", "pipe:1", "-nostats", "-loglevel", "warning"};
    args.insert(args.end(), arguments.begin(), arguments.end());

    int last_percent = -1;
    auto parse_line = [&](std::string_view line) {
        const double seconds = parse_progress_line(line);
        if (seconds < 0.0) return;
        if (expected_duration_sec > 0.0 && progress) {
            const int percent = std::clamp(
                static_cast<int>(seconds * 100.0 / expected_duration_sec), 0, 100);
            if (percent != last_percent) {
                last_percent = percent;
                progress(percent, stage + " " + std::to_string(percent) + "%");
            }
        }
    };

    ProcessOptions options;
    options.cwd = cwd;
    options.cancel = cancel;
    options.on_stdout = parse_line;
    result.process = run_process(args, options);
    result.cancelled = result.process.cancelled;
    result.ok = result.process.ok();
    if (!result.ok) {
        result.error = result.process.error;
        if (result.process.stderr_text.size() > 0) {
            result.error = result.process.output_tail(5000);
        }
        if (result.error.empty()) result.error = "ffmpeg завершился с ошибкой";
    }
    return result;
}

} // namespace tiktokcliper
