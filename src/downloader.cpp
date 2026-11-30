#include "downloader.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <regex>
#include <sstream>

#include "logger.h"
#include "process_runner.h"
#include "util.h"

namespace tiktokcliper {
namespace {

struct ParsedUrl {
    std::string scheme;
    std::string host;
    std::string path;
    std::string query;
};

std::optional<ParsedUrl> parse_url(std::string url) {
    url = trim(url);
    if (url.empty()) return std::nullopt;
    if (!starts_with(to_lower(url), "http://") && !starts_with(to_lower(url), "https://")) {
        url = "https://" + url;
    }
    ParsedUrl parsed;
    const auto scheme_end = url.find("://");
    if (scheme_end == std::string::npos) return std::nullopt;
    parsed.scheme = to_lower(url.substr(0, scheme_end));
    if (parsed.scheme != "http" && parsed.scheme != "https") return std::nullopt;
    const std::size_t authority_start = scheme_end + 3;
    const std::size_t path_start = url.find_first_of("/?#", authority_start);
    std::string authority = url.substr(authority_start,
        path_start == std::string::npos ? std::string::npos : path_start - authority_start);
    const auto at = authority.rfind('@');
    if (at != std::string::npos) authority = authority.substr(at + 1);
    const auto colon = authority.find(':');
    parsed.host = to_lower(colon == std::string::npos ? authority : authority.substr(0, colon));
    if (path_start == std::string::npos) return parsed;
    const std::size_t query_start = url.find('?', path_start);
    parsed.path = url.substr(path_start, query_start == std::string::npos
        ? std::string::npos : query_start - path_start);
    if (query_start != std::string::npos) parsed.query = url.substr(query_start);
    return parsed;
}

bool host_is(const std::string& host, std::string_view base) {
    if (host == base) return true;
    const std::string suffix = "." + std::string(base);
    return ends_with(host, suffix);
}

std::string url_path_without_trailing_slash(const std::string& path) {
    std::string result = path;
    while (result.size() > 1 && result.back() == '/') result.pop_back();
    return result;
}

std::vector<std::string> path_parts(const std::string& path) {
    std::vector<std::string> parts;
    for (const auto& part : split(path, '/')) {
        if (!part.empty()) parts.push_back(part);
    }
    return parts;
}

std::string twitch_channel_videos_url(const std::string& channel) {
    return "https://www.twitch.tv/" + channel + "/videos?filter=archives&sort=time";
}

std::string newest_file_with_extension(const std::filesystem::path& dir,
                                       const std::vector<std::string>& suffixes) {
    std::error_code ec;
    std::filesystem::path best;
    std::filesystem::file_time_type best_time{};
    if (!std::filesystem::is_directory(dir, ec)) return {};
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const std::string filename = to_lower(entry.path().filename().string());
        bool matches = false;
        for (const auto& suffix : suffixes) {
            if (ends_with(filename, to_lower(suffix))) {
                matches = true;
                break;
            }
        }
        if (!matches) continue;
        // Skip yt-dlp split intermediate streams ("name.f395.mp4") and
        // unfinished partials; only fully merged/whole files count.
        const std::string stem = entry.path().stem().string();
        if (stem.size() >= 2 && stem.back() != 'f') {
            const auto dot_f = stem.rfind(".f");
            if (dot_f != std::string::npos && dot_f + 2 < stem.size() &&
                std::all_of(stem.begin() + dot_f + 2, stem.end(),
                            [](unsigned char c) { return std::isdigit(c); })) {
                continue;
            }
        }
        const auto time = entry.last_write_time(ec);
        if (best.empty() || time > best_time) {
            best = entry.path();
            best_time = time;
        }
    }
    return path_to_utf8(best);
}

std::string read_first_line(const std::filesystem::path& file) {
    auto text = read_text_file(file);
    if (!text) return {};
    const auto newline = text->find_first_of("\r\n");
    return trim(newline == std::string::npos ? *text : text->substr(0, newline));
}

std::string json_string(const nlohmann::json& object, const char* key) {
    if (!object.is_object()) return {};
    auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string{};
}

} // namespace

bool is_supported_video_url(std::string_view url) {
    return !normalize_video_url(url).empty();
}

std::string normalize_video_url(std::string_view url, std::string* error) {
    const auto parsed = parse_url(std::string(url));
    if (!parsed) {
        if (error) *error = "некорректная ссылка";
        return {};
    }
    if (host_is(parsed->host, "youtu.be")) {
        if (parsed->path.size() <= 1) {
            if (error) *error = "в ссылке youtu.be нет идентификатора видео";
            return {};
        }
        return "https://" + parsed->host + parsed->path + parsed->query;
    }
    if (host_is(parsed->host, "youtube.com")) {
        const auto parts = path_parts(parsed->path);
        if (parts.empty()) {
            if (error) *error = "укажите ссылку на YouTube-видео, а не главную страницу";
            return {};
        }
        const std::string& first = parts.front();
        if (first == "watch" || first == "shorts" || first == "live" || first == "embed" ||
            first == "v") {
            return "https://" + parsed->host + parsed->path + parsed->query;
        }
        if (first == "playlist") {
            if (error) *error = "плейлисты YouTube не поддерживаются: нужна ссылка на видео";
            return {};
        }
        if (error) *error = "не удалось распознать ссылку YouTube";
        return {};
    }
    if (host_is(parsed->host, "clips.twitch.tv")) {
        if (parsed->path.size() <= 1) {
            if (error) *error = "в ссылке на клип Twitch нет идентификатора";
            return {};
        }
        return "https://" + parsed->host + parsed->path + parsed->query;
    }
    if (host_is(parsed->host, "twitch.tv")) {
        const auto parts = path_parts(parsed->path);
        if (parts.empty()) {
            if (error) *error = "укажите ссылку на Twitch VOD, клип или канал";
            return {};
        }
        const std::string& first = parts.front();
        if (first == "videos" || first == "clip") {
            return "https://" + parsed->host + parsed->path + parsed->query;
        }
        // A bare channel is resolved by yt-dlp's channel videos tab. This is
        // deliberately not a custom Twitch API implementation: the external
        // downloader owns authentication, pagination and stream selection.
        if (parts.size() == 1 &&
            first != "directory" && first != "search" && first != "settings" &&
            first != "subscriptions" && first != "inventory" && first != "wallet" &&
            first != "drops" && first != "friends" && first != "following") {
            return twitch_channel_videos_url(first);
        }
        return "https://" + parsed->host + parsed->path + parsed->query;
    }
    if (error) *error = "поддерживаются только Twitch и YouTube";
    return {};
}

DownloadResult download(const std::string& url,
                        const std::filesystem::path& out_dir,
                        const AppConfig& config,
                        DownloadProgressFn progress,
                        std::atomic<bool>* cancel) {
    DownloadResult result;
    std::string url_error;
    const std::string normalized = normalize_video_url(url, &url_error);
    if (normalized.empty()) {
        result.error = url_error;
        return result;
    }
    if (!ensure_directory(out_dir, &result.error)) {
        return result;
    }

    std::error_code ec;
    const auto last_path_file = out_dir / ".last_path.txt";
    std::filesystem::remove(last_path_file, ec);

    const auto parsed = parse_url(normalized);
    bool channel_playlist = false;
    if (parsed && host_is(parsed->host, "twitch.tv")) {
        const auto parts = path_parts(parsed->path);
        channel_playlist = parts.size() >= 2 && parts[1] == "videos";
    }

    const std::string output_template =
        path_to_utf8(out_dir / "%(title).120B [%(id)s].%(ext)s");

    std::vector<std::string> args = {
        config.binaries.yt_dlp,
        "--newline",
        "--no-color",
        "--progress",
        "--retries", std::to_string(std::max(0, config.downloader.retries)),
        "--fragment-retries", std::to_string(std::max(0, config.downloader.retries)),
        "--concurrent-fragments", "4",
        "-f", config.downloader.format,
        "--merge-output-format", "mp4",
        "--write-info-json",
        "--restrict-filenames",
        "--no-mtime",
        "-o", output_template,
        "--print-to-file", "after_move:filepath",
        path_to_utf8(last_path_file),
    };

    if (channel_playlist) {
        args.insert(args.end(), {"--playlist-items", "1"});
    } else {
        args.push_back("--no-playlist");
    }
    if (config.downloader.write_subs) {
        // Whisper handles transcription; this only saves sidecar subtitles.
        // A sidecar subtitle failure (e.g. HTTP 429) must not abort the media
        // download, so tolerate yt-dlp's non-zero exit if a video was produced.
        args.insert(args.end(), {"--write-subs", "--write-auto-subs",
                                 "--sub-langs", "ru.*,en.*", "--convert-subs", "srt",
                                 "--ignore-errors"});
    }
    if (config.downloader.write_chat) {
        args.push_back("--write-comments");
    }
    if (!config.downloader.cookies_file.empty()) {
        args.insert(args.end(), {"--cookies", config.downloader.cookies_file});
    }
    if (!config.downloader.cookies_from_browser.empty()) {
        args.insert(args.end(), {"--cookies-from-browser", config.downloader.cookies_from_browser});
    }
    if (!config.downloader.proxy.empty()) {
        args.insert(args.end(), {"--proxy", config.downloader.proxy});
    }
    for (const auto& extra : config.downloader.extra_args) {
        args.push_back(extra);
    }
    args.push_back("--");
    args.push_back(normalized);

    LOG_INFO("yt-dlp: ", normalized);
    if (progress) progress(0, "запуск yt-dlp");

    std::regex percent_re(R"(\[download\]\s+([0-9]+(?:\.[0-9]+)?)%)");
    auto parse_line = [&](std::string_view line) {
        const std::string text(line);
        std::smatch match;
        if (std::regex_search(text, match, percent_re)) {
            try {
                int percent = static_cast<int>(std::round(std::stod(match[1].str())));
                percent = std::clamp(percent, 0, 100);
                if (progress) progress(percent, "скачивание " + std::to_string(percent) + "%");
            } catch (...) {
            }
        }
        if (text.find("[Merger]") != std::string::npos ||
            text.find("[FixupM3u8]") != std::string::npos ||
            text.find("[VideoConvertor]") != std::string::npos) {
            if (progress) progress(99, "склейка потоков");
        }
    };

    ProcessOptions options;
    options.cancel = cancel;
    options.timeout_sec = config.downloader.timeout_sec;
    options.on_stdout = parse_line;
    options.on_stderr = parse_line;

    const auto process = run_process(args, options);
    if (process.cancelled) {
        result.cancelled = true;
        result.error = "скачивание отменено";
        return result;
    }

    // Resolve the produced media file first. yt-dlp may exit non-zero for a
    // non-fatal side issue (e.g. a subtitle 429 or a missing chat file) while
    // still having written a complete, valid video. Only fail when no usable
    // video exists.
    std::string path_text = read_first_line(last_path_file);
    if (path_text.empty()) {
        path_text = newest_file_with_extension(
            out_dir, {".mp4", ".mkv", ".webm", ".mov", ".flv", ".m4v"});
    }

    std::filesystem::path video_path;
    bool have_video = false;
    if (!path_text.empty()) {
        video_path = path_from_utf8(path_text);
        if (!video_path.is_absolute()) video_path = out_dir / video_path;
        have_video = std::filesystem::is_regular_file(video_path, ec) &&
                     file_size_safe(video_path) > 0;
    }

    if (!process.ok() && !have_video) {
        result.error = "yt-dlp: " + process.output_tail(5000);
        if (result.error == "yt-dlp: ") result.error = process.error;
        return result;
    }
    if (!have_video) {
        result.error = path_text.empty()
            ? "yt-dlp завершился, но не создал видеофайл"
            : "видеофайл не найден: " + path_to_utf8(video_path);
        return result;
    }
    if (!process.ok()) {
        LOG_WARN("yt-dlp завершился с ошибкой, но видеофайл создан; продолжаем. ",
                 "Хвост лога: ", trim(process.output_tail(800)));
    }

    result.video_path = video_path;
    result.meta = nlohmann::json::object();
    const std::string info_path = newest_file_with_extension(out_dir, {".info.json"});
    if (!info_path.empty()) {
        nlohmann::json info;
        if (read_json_file(path_from_utf8(info_path), info, nullptr)) {
            result.meta = std::move(info);
        }
    }
    if (result.meta.is_object()) {
        result.meta["local_path"] = path_to_utf8(video_path);
        if (!result.meta.contains("title")) result.meta["title"] = video_path.stem().string();
        if (!result.meta.contains("uploader")) {
            std::string uploader = json_string(result.meta, "channel");
            if (uploader.empty()) uploader = json_string(result.meta, "creator");
            result.meta["uploader"] = uploader;
        }
        if (!result.meta.contains("duration")) result.meta["duration"] = 0.0;
        if (!result.meta.contains("id")) result.meta["id"] = make_id(4);
        if (!result.meta.contains("game")) {
            std::string game;
            if (result.meta.contains("categories") && result.meta["categories"].is_array() &&
                !result.meta["categories"].empty() && result.meta["categories"][0].is_string()) {
                game = result.meta["categories"][0].get<std::string>();
            }
            result.meta["game"] = game;
        }
    } else {
        result.meta = {{"title", video_path.stem().string()}, {"uploader", ""},
                       {"duration", 0.0}, {"id", make_id(4)}, {"game", ""},
                       {"local_path", path_to_utf8(video_path)}};
    }

    // yt-dlp's chat/comments outputs are optional and format-dependent. Use
    // them when present, but never fail a download because chat is missing.
    std::string chat = newest_file_with_extension(out_dir, {".live_chat.json", ".chat.json"});
    if (chat.empty()) {
        const auto stem = video_path.stem().string();
        const std::vector<std::filesystem::path> candidates = {
            out_dir / (stem + ".live_chat.json"),
            out_dir / (stem + ".chat.json")};
        for (const auto& candidate : candidates) {
            if (std::filesystem::is_regular_file(candidate, ec)) {
                chat = path_to_utf8(candidate);
                break;
            }
        }
    }
    if (!chat.empty()) result.chat_path = path_from_utf8(chat);

    if (progress) progress(100, "скачивание завершено");
    result.ok = true;
    return result;
}

} // namespace tiktokcliper
