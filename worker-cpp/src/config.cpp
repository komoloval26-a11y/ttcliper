#include "config.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

#include "util.h"

namespace tiktokcliper {
namespace {

using nlohmann::json;

double get_number(const json& object, const char* key, double fallback) {
    if (!object.is_object()) return fallback;
    auto it = object.find(key);
    if (it == object.end() || !it->is_number()) return fallback;
    return it->get<double>();
}

int get_int(const json& object, const char* key, int fallback) {
    if (!object.is_object()) return fallback;
    auto it = object.find(key);
    if (it == object.end() || !it->is_number_integer()) return fallback;
    return it->get<int>();
}

bool get_bool(const json& object, const char* key, bool fallback) {
    if (!object.is_object()) return fallback;
    auto it = object.find(key);
    if (it == object.end() || !it->is_boolean()) return fallback;
    return it->get<bool>();
}

std::string get_string(const json& object, const char* key, const std::string& fallback) {
    if (!object.is_object()) return fallback;
    auto it = object.find(key);
    if (it == object.end() || !it->is_string()) return fallback;
    return it->get<std::string>();
}

NormalizedRect get_rect(const json& object, const char* key) {
    NormalizedRect rect;
    if (!object.is_object()) return rect;
    auto it = object.find(key);
    if (it == object.end() || !it->is_object()) return rect;
    rect.x = get_number(*it, "x", 0.0);
    rect.y = get_number(*it, "y", 0.0);
    rect.w = get_number(*it, "w", 0.0);
    rect.h = get_number(*it, "h", 0.0);
    rect.valid = rect.w > 0.01 && rect.h > 0.01 && rect.x >= 0.0 && rect.y >= 0.0 &&
                 rect.x < 1.0 && rect.y < 1.0 && rect.x + rect.w <= 1.001 &&
                 rect.y + rect.h <= 1.001;
    return rect;
}

std::vector<std::string> get_string_array(const json& object, const char* key) {
    std::vector<std::string> values;
    if (!object.is_object()) return values;
    auto it = object.find(key);
    if (it == object.end() || !it->is_array()) return values;
    for (const auto& item : *it) {
        if (item.is_string()) values.push_back(item.get<std::string>());
    }
    return values;
}

} // namespace

std::optional<AppConfig> AppConfig::load(const std::filesystem::path& file, std::string* error) {
    const auto absolute_file = absolute_normal(file);
    json root;
    if (!read_json_file(absolute_file, root, error)) {
        return std::nullopt;
    }
    if (!root.is_object()) {
        if (error) *error = "корень config.json должен быть объектом";
        return std::nullopt;
    }

    AppConfig cfg;
    cfg.config_file = absolute_file;
    cfg.base_dir = absolute_file.parent_path();

    const auto server = root.value("server", json::object());
    cfg.server.host = get_string(server, "host", cfg.server.host);
    cfg.server.port = get_int(server, "port", cfg.server.port);
    cfg.server.http_threads = get_int(server, "http_threads", cfg.server.http_threads);
    cfg.server.open_browser = get_bool(server, "open_browser", cfg.server.open_browser);

    const auto paths = root.value("paths", json::object());
    cfg.paths.output = path_from_utf8(get_string(paths, "output", "output"));
    cfg.paths.work = path_from_utf8(get_string(paths, "work", "work"));
    cfg.paths.cache = path_from_utf8(get_string(paths, "cache", "cache"));
    cfg.paths.models = path_from_utf8(get_string(paths, "models", "models"));
    cfg.paths.assets = path_from_utf8(get_string(paths, "assets", "assets"));
    cfg.paths.cover_templates =
        path_from_utf8(get_string(paths, "cover_templates", "assets/cover_templates"));
    cfg.paths.fonts = path_from_utf8(get_string(paths, "fonts", "assets/fonts"));
    cfg.paths.log_file =
        path_from_utf8(get_string(paths, "log_file", "output/logs/tiktokcliper.log"));
    cfg.paths.profile_file =
        path_from_utf8(get_string(paths, "profile_file", "output/profile.json"));
    cfg.paths.clips_file =
        path_from_utf8(get_string(paths, "clips_file", "output/clips.json"));

    const auto binaries = root.value("binaries", json::object());
    cfg.binaries.yt_dlp = get_string(binaries, "yt_dlp", cfg.binaries.yt_dlp);
    cfg.binaries.ffmpeg = get_string(binaries, "ffmpeg", cfg.binaries.ffmpeg);
    cfg.binaries.ffprobe = get_string(binaries, "ffprobe", cfg.binaries.ffprobe);
    cfg.binaries.real_esrgan = get_string(binaries, "real_esrgan", cfg.binaries.real_esrgan);

    const auto downloader = root.value("downloader", json::object());
    cfg.downloader.format = get_string(downloader, "format", cfg.downloader.format);
    cfg.downloader.write_subs = get_bool(downloader, "write_subs", cfg.downloader.write_subs);
    cfg.downloader.write_chat = get_bool(downloader, "write_chat", cfg.downloader.write_chat);
    cfg.downloader.cookies_file =
        get_string(downloader, "cookies_file", cfg.downloader.cookies_file);
    cfg.downloader.cookies_from_browser =
        get_string(downloader, "cookies_from_browser", cfg.downloader.cookies_from_browser);
    cfg.downloader.proxy = get_string(downloader, "proxy", cfg.downloader.proxy);
    cfg.downloader.retries = get_int(downloader, "retries", cfg.downloader.retries);
    cfg.downloader.timeout_sec = get_int(downloader, "timeout_sec", cfg.downloader.timeout_sec);
    cfg.downloader.extra_args = get_string_array(downloader, "extra_args");

    const auto analyzer = root.value("analyzer", json::object());
    cfg.analyzer.window_sec = get_number(analyzer, "window_sec", cfg.analyzer.window_sec);
    cfg.analyzer.step_sec = get_number(analyzer, "step_sec", cfg.analyzer.step_sec);
    cfg.analyzer.padding_sec = get_number(analyzer, "padding_sec", cfg.analyzer.padding_sec);
    cfg.analyzer.min_score = get_number(analyzer, "min_score", cfg.analyzer.min_score);
    cfg.analyzer.min_clip_sec = get_number(analyzer, "min_clip_sec", cfg.analyzer.min_clip_sec);
    cfg.analyzer.max_clips = get_int(analyzer, "max_clips", cfg.analyzer.max_clips);
    cfg.analyzer.llm_max_windows = get_int(analyzer, "llm_max_windows", cfg.analyzer.llm_max_windows);
    cfg.analyzer.weight_audio = get_number(analyzer, "weight_audio", cfg.analyzer.weight_audio);
    cfg.analyzer.weight_motion = get_number(analyzer, "weight_motion", cfg.analyzer.weight_motion);
    cfg.analyzer.weight_llm = get_number(analyzer, "weight_llm", cfg.analyzer.weight_llm);
    cfg.analyzer.motion_sample_fps = get_int(analyzer, "motion_sample_fps", cfg.analyzer.motion_sample_fps);
    cfg.analyzer.motion_width = get_int(analyzer, "motion_width", cfg.analyzer.motion_width);
    cfg.analyzer.motion_height = get_int(analyzer, "motion_height", cfg.analyzer.motion_height);
    cfg.analyzer.audio_sample_rate = get_int(analyzer, "audio_sample_rate", cfg.analyzer.audio_sample_rate);

    const auto llm = root.value("llm", json::object());
    cfg.llm.enabled = get_bool(llm, "enabled", cfg.llm.enabled);
    cfg.llm.provider = to_lower(get_string(llm, "provider", cfg.llm.provider));
    cfg.llm.base_url = get_string(llm, "base_url", cfg.llm.base_url);
    cfg.llm.model = get_string(llm, "model", cfg.llm.model);
    cfg.llm.api_key = get_string(llm, "api_key", cfg.llm.api_key);
    cfg.llm.timeout_sec = get_int(llm, "timeout_sec", cfg.llm.timeout_sec);
    cfg.llm.connect_timeout_sec = get_int(llm, "connect_timeout_sec", cfg.llm.connect_timeout_sec);
    cfg.llm.batch_size = get_int(llm, "batch_size", cfg.llm.batch_size);
    cfg.llm.temperature = get_number(llm, "temperature", cfg.llm.temperature);
    cfg.llm.max_input_chars = get_int(llm, "max_input_chars", cfg.llm.max_input_chars);
    if (cfg.llm.api_key.empty()) {
        cfg.llm.api_key = get_env_string("OPENAI_API_KEY");
    }

    const auto whisper = root.value("whisper", json::object());
    cfg.whisper.enabled = get_bool(whisper, "enabled", cfg.whisper.enabled);
    cfg.whisper.model = path_from_utf8(get_string(whisper, "model", "models/ggml-large-v3.bin"));
    cfg.whisper.language = to_lower(get_string(whisper, "language", cfg.whisper.language));
    cfg.whisper.threads = get_int(whisper, "threads", cfg.whisper.threads);
    cfg.whisper.use_gpu = get_bool(whisper, "use_gpu", cfg.whisper.use_gpu);
    cfg.whisper.chunk_sec = get_int(whisper, "chunk_sec", cfg.whisper.chunk_sec);
    cfg.whisper.overlap_sec = get_int(whisper, "overlap_sec", cfg.whisper.overlap_sec);
    cfg.whisper.translate_unknown_to_english =
        get_bool(whisper, "translate_unknown_to_english", cfg.whisper.translate_unknown_to_english);

    const auto clipper = root.value("clipper", json::object());
    cfg.clipper.reencode_fallback =
        get_bool(clipper, "reencode_fallback", cfg.clipper.reencode_fallback);
    cfg.clipper.preset = get_string(clipper, "preset", cfg.clipper.preset);
    cfg.clipper.crf = get_int(clipper, "crf", cfg.clipper.crf);

    const auto compositor = root.value("compositor", json::object());
    cfg.compositor.width = get_int(compositor, "width", cfg.compositor.width);
    cfg.compositor.height = get_int(compositor, "height", cfg.compositor.height);
    cfg.compositor.webcam_height = get_int(compositor, "webcam_height", cfg.compositor.webcam_height);
    cfg.compositor.game_height = get_int(compositor, "game_height", cfg.compositor.game_height);
    cfg.compositor.layout = to_lower(get_string(compositor, "layout", cfg.compositor.layout));
    cfg.compositor.webcam_position =
        to_lower(get_string(compositor, "webcam_position", cfg.compositor.webcam_position));
    cfg.compositor.fps = get_int(compositor, "fps", cfg.compositor.fps);
    cfg.compositor.webcam_bbox = get_rect(compositor, "webcam_bbox");
    cfg.compositor.webcam_path =
        path_from_utf8(get_string(compositor, "webcam_path", ""));
    cfg.compositor.blur_background =
        get_bool(compositor, "blur_background", cfg.compositor.blur_background);
    cfg.compositor.rounded_corners =
        get_bool(compositor, "rounded_corners", cfg.compositor.rounded_corners);
    cfg.compositor.corner_radius =
        get_int(compositor, "corner_radius", cfg.compositor.corner_radius);
    cfg.compositor.shadow = get_bool(compositor, "shadow", cfg.compositor.shadow);

    const auto subtitles = root.value("subtitles", json::object());
    cfg.subtitles.enabled = get_bool(subtitles, "enabled", cfg.subtitles.enabled);
    cfg.subtitles.font_name = get_string(subtitles, "font_name", cfg.subtitles.font_name);
    cfg.subtitles.font_file =
        path_from_utf8(get_string(subtitles, "font_file", "assets/fonts/Montserrat-Bold.ttf"));
    cfg.subtitles.font_size = get_int(subtitles, "font_size", cfg.subtitles.font_size);
    cfg.subtitles.margin_v = get_int(subtitles, "margin_v", cfg.subtitles.margin_v);
    cfg.subtitles.max_chars = get_int(subtitles, "max_chars", cfg.subtitles.max_chars);
    cfg.subtitles.outline = get_int(subtitles, "outline", cfg.subtitles.outline);
    cfg.subtitles.shadow = get_int(subtitles, "shadow", cfg.subtitles.shadow);
    cfg.subtitles.alignment = get_int(subtitles, "alignment", cfg.subtitles.alignment);
    cfg.subtitles.primary_colour =
        get_string(subtitles, "primary_colour", cfg.subtitles.primary_colour);
    cfg.subtitles.outline_colour =
        get_string(subtitles, "outline_colour", cfg.subtitles.outline_colour);
    cfg.subtitles.back_colour =
        get_string(subtitles, "back_colour", cfg.subtitles.back_colour);

    const auto cover = root.value("cover", json::object());
    cfg.cover.enabled = get_bool(cover, "enabled", cfg.cover.enabled);
    cfg.cover.width = get_int(cover, "width", cfg.cover.width);
    cfg.cover.height = get_int(cover, "height", cfg.cover.height);
    cfg.cover.template_path =
        path_from_utf8(get_string(cover, "template_path", "assets/cover_templates/template_01.png"));
    cfg.cover.font_file =
        path_from_utf8(get_string(cover, "font_file", "assets/fonts/Montserrat-Bold.ttf"));
    cfg.cover.font_name = get_string(cover, "font_name", cfg.cover.font_name);

    const auto enhance = root.value("enhance", json::object());
    cfg.enhance.enabled = get_bool(enhance, "enabled", cfg.enhance.enabled);
    cfg.enhance.real_esrgan = get_bool(enhance, "real_esrgan", cfg.enhance.real_esrgan);
    cfg.enhance.filter_chain = get_string(enhance, "filter_chain", cfg.enhance.filter_chain);
    cfg.enhance.upscale_factor = get_int(enhance, "upscale_factor", cfg.enhance.upscale_factor);

    const auto profile = root.value("profile", json::object());
    cfg.profile.name = get_string(profile, "name", cfg.profile.name);
    cfg.profile.tiktok_nick = get_string(profile, "tiktok_nick", cfg.profile.tiktok_nick);
    cfg.profile.avatar = path_from_utf8(get_string(profile, "avatar", ""));

    // The vertical canvas is fixed. If the user changed only one of the two
    // panel heights, derive the other one and keep even dimensions for H.264.
    if (cfg.compositor.width % 2 != 0) ++cfg.compositor.width;
    if (cfg.compositor.height % 2 != 0) ++cfg.compositor.height;
    if (cfg.compositor.webcam_height + cfg.compositor.game_height != cfg.compositor.height ||
        cfg.compositor.game_height <= 0 || cfg.compositor.webcam_height <= 0) {
        cfg.compositor.webcam_height =
            std::clamp(cfg.compositor.webcam_height, 160, cfg.compositor.height - 160);
        cfg.compositor.webcam_height &= ~1;
        cfg.compositor.game_height = cfg.compositor.height - cfg.compositor.webcam_height;
    }
    if (cfg.compositor.game_height % 2 != 0) --cfg.compositor.game_height;
    if (cfg.compositor.webcam_height % 2 != 0) --cfg.compositor.webcam_height;

    cfg.resolve_paths();
    if (!cfg.validate(error)) {
        return std::nullopt;
    }
    return cfg;
}

std::filesystem::path AppConfig::resolve(const std::filesystem::path& path) const {
    if (path.empty()) return path;
    if (path.is_absolute()) return path.lexically_normal();
    return (base_dir / path).lexically_normal();
}

void AppConfig::resolve_paths() {
    paths.output = resolve(paths.output);
    paths.work = resolve(paths.work);
    paths.cache = resolve(paths.cache);
    paths.models = resolve(paths.models);
    paths.assets = resolve(paths.assets);
    paths.cover_templates = resolve(paths.cover_templates);
    paths.fonts = resolve(paths.fonts);
    paths.log_file = resolve(paths.log_file);
    paths.profile_file = resolve(paths.profile_file);
    paths.clips_file = resolve(paths.clips_file);
    whisper.model = resolve(whisper.model);
    subtitles.font_file = resolve(subtitles.font_file);
    cover.template_path = resolve(cover.template_path);
    cover.font_file = resolve(cover.font_file);
    profile.avatar = resolve(profile.avatar);
    compositor.webcam_path = resolve(compositor.webcam_path);
}

bool AppConfig::validate(std::string* error) const {
    auto fail = [&](const std::string& message) {
        if (error) *error = message;
        return false;
    };
    if (server.port <= 0 || server.port > 65535) return fail("server.port вне диапазона 1..65535");
    if (analyzer.window_sec < 5.0) return fail("analyzer.window_sec должен быть >= 5");
    if (analyzer.step_sec <= 0.0) return fail("analyzer.step_sec должен быть > 0");
    if (analyzer.padding_sec < 0.0) return fail("analyzer.padding_sec должен быть >= 0");
    if (analyzer.min_score < 0.0 || analyzer.min_score > 10.0)
        return fail("analyzer.min_score должен быть в диапазоне 0..10");
    if (analyzer.max_clips <= 0) return fail("analyzer.max_clips должен быть > 0");
    if (analyzer.weight_audio < 0.0 || analyzer.weight_motion < 0.0 || analyzer.weight_llm < 0.0)
        return fail("веса анализатора не могут быть отрицательными");
    if (analyzer.weight_audio + analyzer.weight_motion + analyzer.weight_llm <= 0.0)
        return fail("сумма весов анализатора должна быть > 0");
    if (analyzer.motion_width < 64 || analyzer.motion_height < 36)
        return fail("motion analysis resolution слишком мала");
    if (analyzer.audio_sample_rate < 8000) return fail("audio_sample_rate слишком мал");
    if (llm.batch_size < 1 || llm.batch_size > 32) return fail("llm.batch_size должен быть 1..32");
    if (llm.provider != "ollama" && llm.provider != "openai")
        return fail("llm.provider должен быть ollama или openai");
    if (whisper.chunk_sec < 60) return fail("whisper.chunk_sec должен быть >= 60");
    if (whisper.overlap_sec < 0 || whisper.overlap_sec >= whisper.chunk_sec)
        return fail("whisper.overlap_sec должен быть меньше chunk_sec");
    if (compositor.width < 360 || compositor.height < 640)
        return fail("compositor dimensions слишком малы");
    if (compositor.fps < 15 || compositor.fps > 120)
        return fail("compositor.fps должен быть 15..120");
    if (compositor.layout != "auto" && compositor.layout != "zalipalka" &&
        compositor.layout != "stack" && compositor.layout != "overlay" && compositor.layout != "crop")
        return fail("compositor.layout должен быть auto|zalipalka|stack|overlay|crop");
    if (cover.width < 320 || cover.height < 320) return fail("cover dimensions слишком малы");
    if (subtitles.max_chars < 10) return fail("subtitles.max_chars должен быть >= 10");
    return true;
}

nlohmann::json AppConfig::to_json() const {
    json root;
    root["server"] = {{"host", server.host}, {"port", server.port}};
    root["paths"] = {
        {"output", path_to_utf8(paths.output)},
        {"work", path_to_utf8(paths.work)},
        {"cache", path_to_utf8(paths.cache)},
        {"models", path_to_utf8(paths.models)},
        {"assets", path_to_utf8(paths.assets)}};
    root["binaries"] = {
        {"yt_dlp", binaries.yt_dlp},
        {"ffmpeg", binaries.ffmpeg},
        {"real_esrgan", binaries.real_esrgan}};
    root["analyzer"] = {
        {"window_sec", analyzer.window_sec},
        {"step_sec", analyzer.step_sec},
        {"padding_sec", analyzer.padding_sec},
        {"min_score", analyzer.min_score},
        {"max_clips", analyzer.max_clips},
        {"weights", {{"audio", analyzer.weight_audio},
                     {"motion", analyzer.weight_motion},
                     {"llm", analyzer.weight_llm}}}};
    root["llm"] = {
        {"enabled", llm.enabled},
        {"provider", llm.provider},
        {"base_url", llm.base_url},
        {"model", llm.model}};
    root["whisper"] = {
        {"enabled", whisper.enabled},
        {"model", path_to_utf8(whisper.model)},
        {"language", whisper.language}};
    root["compositor"] = {
        {"width", compositor.width},
        {"height", compositor.height},
        {"layout", compositor.layout},
        {"webcam_position", compositor.webcam_position}};
    root["profile"] = {
        {"name", profile.name},
        {"tiktok_nick", profile.tiktok_nick}};
    return root;
}

} // namespace tiktokcliper
