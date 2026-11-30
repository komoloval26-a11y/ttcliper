#include "subtitler.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <sstream>

#include "ffmpeg_util.h"
#include "logger.h"
#include "media.h"
#include "util.h"

namespace tiktokcliper {
namespace {

std::size_t utf8_codepoints(std::string_view text) {
    std::size_t count = 0;
    for (unsigned char c : text) {
        if ((c & 0xC0u) != 0x80u) ++count;
    }
    return count;
}

std::string strip_subtitle_markup(std::string text) {
    std::string result;
    result.reserve(text.size());
    bool in_tag = false;
    for (char c : text) {
        if (c == '<') {
            in_tag = true;
            continue;
        }
        if (c == '>') {
            in_tag = false;
            continue;
        }
        if (in_tag) continue;
        if (c == '\r' || c == '\n') {
            result.push_back(' ');
        } else if (static_cast<unsigned char>(c) >= 32) {
            result.push_back(c);
        }
    }
    return trim(result);
}

std::vector<std::string> wrap_words(std::string_view text, int max_chars) {
    std::vector<std::string> lines;
    std::string current;
    std::istringstream words{std::string(text)};
    std::string word;
    const std::size_t limit = static_cast<std::size_t>(std::max(8, max_chars));
    while (words >> word) {
        if (utf8_codepoints(word) > limit) {
            if (!current.empty()) {
                lines.push_back(current);
                current.clear();
            }
            // Hard-split an overlong word by UTF-8 code points.
            std::string chunk;
            std::size_t count = 0;
            for (std::size_t i = 0; i < word.size();) {
                const unsigned char c = static_cast<unsigned char>(word[i]);
                std::size_t length = 1;
                if ((c & 0xE0u) == 0xC0u) length = 2;
                else if ((c & 0xF0u) == 0xE0u) length = 3;
                else if ((c & 0xF8u) == 0xF0u) length = 4;
                length = std::min(length, word.size() - i);
                if (count >= limit) {
                    lines.push_back(chunk);
                    chunk.clear();
                    count = 0;
                }
                chunk.append(word, i, length);
                ++count;
                i += length;
            }
            if (!chunk.empty()) lines.push_back(chunk);
            continue;
        }
        const std::size_t proposed = utf8_codepoints(current) +
            (current.empty() ? 0 : 1) + utf8_codepoints(word);
        if (proposed > limit && !current.empty()) {
            lines.push_back(current);
            current = word;
        } else {
            if (!current.empty()) current.push_back(' ');
            current += word;
        }
    }
    if (!current.empty()) lines.push_back(current);
    if (lines.empty()) lines.emplace_back();
    return lines;
}

std::string srt_time(double seconds) {
    if (seconds < 0.0) seconds = 0.0;
    const auto total_ms = static_cast<std::int64_t>(std::llround(seconds * 1000.0));
    const std::int64_t hours = total_ms / 3'600'000;
    const std::int64_t minutes = (total_ms % 3'600'000) / 60'000;
    const std::int64_t secs = (total_ms % 60'000) / 1000;
    const std::int64_t ms = total_ms % 1000;
    std::ostringstream out;
    out << std::setfill('0') << std::setw(2) << hours << ':'
        << std::setw(2) << minutes << ':' << std::setw(2) << secs << ','
        << std::setw(3) << ms;
    return out.str();
}

std::string escape_style(std::string value) {
    value = replace_all(value, "'", "");
    value = replace_all(value, "\r", "");
    value = replace_all(value, "\n", "");
    return value;
}

} // namespace

std::string Subtitler::text_for_clip(const std::vector<TranscriptSegment>& transcript,
                                     double clip_start,
                                     double clip_end,
                                     std::size_t max_bytes) {
    std::string text;
    for (const auto& segment : transcript) {
        if (segment.end <= clip_start || segment.start >= clip_end) continue;
        if (!text.empty()) text.push_back(' ');
        text += segment.text;
        if (text.size() >= max_bytes) break;
    }
    text = trim(text);
    if (text.size() > max_bytes) text = truncate_utf8(text, max_bytes);
    return text;
}

bool Subtitler::write_srt(const std::vector<TranscriptSegment>& transcript,
                          double clip_start,
                          double clip_end,
                          const AppConfig& config,
                          const std::filesystem::path& srt_path,
                          std::string* error) {
    if (clip_end <= clip_start) {
        if (error) *error = "некорректный диапазон для субтитров";
        return false;
    }
    std::vector<std::string> blocks;
    int index = 1;
    for (const auto& segment : transcript) {
        if (segment.end <= clip_start || segment.start >= clip_end) continue;
        const double local_start = std::max(0.0, segment.start - clip_start);
        const double local_end = std::min(clip_end, segment.end) - clip_start;
        if (local_end - local_start < 0.15) continue;
        std::string text = strip_subtitle_markup(segment.text);
        if (text.empty()) continue;
        auto lines = wrap_words(text, config.subtitles.max_chars);
        if (lines.size() > 2) {
            // Split long utterances into consecutive two-line captions.
            const std::size_t groups = (lines.size() + 1) / 2;
            const double part = (local_end - local_start) / static_cast<double>(groups);
            for (std::size_t g = 0; g < groups; ++g) {
                const std::size_t begin = g * 2;
                const std::size_t end = std::min(lines.size(), begin + 2);
                std::string body;
                for (std::size_t i = begin; i < end; ++i) {
                    if (!body.empty()) body.push_back('\n');
                    body += lines[i];
                }
                std::ostringstream block;
                block << index++ << '\n'
                      << srt_time(local_start + part * static_cast<double>(g)) << " --> "
                      << srt_time(local_start + part * static_cast<double>(g + 1)) << '\n'
                      << body << "\n\n";
                blocks.push_back(block.str());
            }
        } else {
            std::string body;
            for (const auto& line : lines) {
                if (!body.empty()) body.push_back('\n');
                body += line;
            }
            std::ostringstream block;
            block << index++ << '\n'
                  << srt_time(local_start) << " --> " << srt_time(local_end) << '\n'
                  << body << "\n\n";
            blocks.push_back(block.str());
        }
    }
    if (blocks.empty()) {
        if (error) *error = "в клипе нет распознанной речи для субтитров";
        return false;
    }
    std::string content;
    for (const auto& block : blocks) content += block;
    if (!write_text_file(srt_path, content, error)) return false;
    LOG_INFO("SRT: ", blocks.size(), " реплик -> ", path_to_utf8(srt_path));
    return true;
}

bool Subtitler::burn(const std::filesystem::path& input,
                     const std::filesystem::path& srt_path,
                     const AppConfig& config,
                     const std::filesystem::path& output,
                     std::atomic<bool>* cancel,
                     ProgressFn progress,
                     std::string* error) {
    if (!std::filesystem::is_regular_file(input)) {
        if (error) *error = "видео для субтитров не найдено";
        return false;
    }
    if (!std::filesystem::is_regular_file(srt_path)) {
        if (error) *error = "SRT-файл не найден";
        return false;
    }
    if (!ensure_directory(output.parent_path(), error)) return false;

    const auto clip_dir = input.parent_path();
    // The clip directory is the ffmpeg cwd; copy subtitles there so no Windows
    // drive letters or spaces need escaping inside the `subtitles` filter.
    const auto subtitle_target = clip_dir / srt_path.filename();
    {
        std::error_code copy_ec;
        if (srt_path.string() != subtitle_target.string()) {
            std::filesystem::copy_file(srt_path, subtitle_target,
                                       std::filesystem::copy_options::overwrite_existing, copy_ec);
        }
    }
    const auto relative_srt = subtitle_target.filename().string();
    // Copying the font there also avoids escaping Windows drive letters.
    bool have_fonts_dir = false;
    if (std::filesystem::is_regular_file(config.subtitles.font_file)) {
        const auto fonts_dir = clip_dir / "fonts";
        std::error_code ec;
        std::filesystem::create_directories(fonts_dir, ec);
        if (!ec) {
            const auto font_target = fonts_dir / config.subtitles.font_file.filename();
            if (!std::filesystem::exists(font_target, ec)) {
                std::filesystem::copy_file(config.subtitles.font_file, font_target,
                    std::filesystem::copy_options::overwrite_existing, ec);
            }
            have_fonts_dir = !ec;
        }
    }

    std::ostringstream style;
    style << "Fontname=" << escape_style(config.subtitles.font_name)
          << ",Fontsize=" << config.subtitles.font_size
          << ",PrimaryColour=" << config.subtitles.primary_colour
          << ",OutlineColour=" << config.subtitles.outline_colour
          << ",BackColour=" << config.subtitles.back_colour
          << ",Outline=" << config.subtitles.outline
          << ",Shadow=" << config.subtitles.shadow
          << ",BorderStyle=1"
          << ",Alignment=" << config.subtitles.alignment
          << ",MarginV=" << config.subtitles.margin_v;

    std::ostringstream filter;
    filter << "subtitles=" << relative_srt;
    if (have_fonts_dir) filter << ":fontsdir=fonts";
    filter << ":force_style='" << style.str() << "'";

    const auto relative_input = input.filename().string();
    const auto relative_output = output.filename().string();
    const double duration = probe_media_duration(input);
    std::vector<std::string> args = {
        "-i", relative_input,
        "-vf", filter.str(),
        "-c:v", "libx264",
        "-preset", "veryfast",
        "-crf", std::to_string(config.clipper.crf),
        "-pix_fmt", "yuv420p",
        "-c:a", "copy",
        "-movflags", "+faststart",
        relative_output};
    LOG_INFO("Вжигание субтитров: ", relative_srt, " -> ", relative_output);
    auto ffmpeg = run_ffmpeg(config.binaries.ffmpeg, args, duration, clip_dir,
                             cancel, progress, "субтитры");
    if (ffmpeg.cancelled) {
        if (error) *error = "вжигание субтитров отменено";
        return false;
    }
    if (!ffmpeg.ok) {
        if (error) *error = "ffmpeg subtitles: " + ffmpeg.error;
        return false;
    }
    if (progress) progress(100, "субтитры вожжены");
    // Active-word highlighting is intentionally a post-MVP task: libass
    // karaoke tags require token-level timestamps and a custom ASS renderer.
    return true;
}

} // namespace tiktokcliper
