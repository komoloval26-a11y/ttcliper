// TiktokCliperWorker: isolated C++20 background render worker.
// No HTTP server, no PostgreSQL, no internet, no social-account secrets.
// Job JSON in; result JSON out. The Node.js backend owns Redis Streams,
// authentication, persistence and scheduling.

#include <atomic>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include <nlohmann/json.hpp>
#include <hiredis/hiredis.h>

#include "analyzer.h"
#include "clipper.h"
#include "compositor.h"
#include "config.h"
#include "logger.h"
#include "media.h"
#include "redis_streams.h"
#include "subtitler.h"
#include "util.h"

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

std::string env_or(const char* name, const std::string& fallback) {
    const char* value = std::getenv(name);
    return value && *value ? std::string(value) : fallback;
}

bool env_bool(const char* name, bool fallback) {
    const std::string v = env_or(name, fallback ? "true" : "false");
    return v == "1" || v == "true" || v == "TRUE" || v == "yes" || v == "on";
}

int env_int(const char* name, int fallback) {
    try { return std::stoi(env_or(name, std::to_string(fallback))); } catch (...) { return fallback; }
}

std::string read_file(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::string s((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return s;
}

json read_json_file(const fs::path& p) {
    return json::parse(read_file(p));
}

tiktokcliper::AppConfig make_config() {
    tiktokcliper::AppConfig cfg;
    cfg.binaries.ffmpeg = env_or("FFMPEG_BIN", "ffmpeg");
    cfg.binaries.ffprobe = env_or("FFPROBE_BIN", "ffprobe");
    cfg.binaries.yt_dlp = env_or("YT_DLP_BIN", "yt-dlp"); // not used by worker
    cfg.binaries.real_esrgan = env_or("REAL_ESRGAN_BIN", "real-esrgan-ncnn-vulkan");

    cfg.paths.output = env_or("WORKER_OUTPUT_DIR", "/srv/worker/output");
    cfg.paths.work = env_or("WORKER_TMP_DIR", "/tmp/tiktokcliper-worker");
    cfg.paths.cache = env_or("WORKER_CACHE_DIR", "/tmp/tiktokcliper-worker-cache");
    cfg.paths.models = env_or("WORKER_MODELS_DIR", "/models");
    cfg.paths.assets = env_or("WORKER_ASSETS_DIR", "/worker/assets");
    cfg.paths.fonts = env_or("WORKER_FONTS_DIR", "/worker/assets/fonts");
    cfg.paths.cover_templates = env_or("WORKER_COVER_TEMPLATES_DIR", "/worker/assets/cover_templates");
    cfg.paths.log_file = env_or("WORKER_LOG_FILE", "/tmp/tiktokcliper-worker.log");

    // Worker is offline. No DB/LLM/social secrets. Local LLM must stay disabled.
    cfg.llm.enabled = false;
    cfg.whisper.enabled = env_bool("WORKER_WHISPER", true);
    cfg.whisper.model = env_or("WORKER_MODEL_PATH", "/models/ggml-base.bin");
    cfg.whisper.language = env_or("WORKER_WHISPER_LANGUAGE", "auto");
    cfg.whisper.threads = env_int("WORKER_THREADS", 0);
    cfg.whisper.use_gpu = false;

    cfg.clipper.crf = env_int("WORKER_CRF", 20);
    cfg.clipper.preset = env_or("WORKER_PRESET", "veryfast");

    cfg.compositor.width = env_int("WORKER_WIDTH", 1080);
    cfg.compositor.height = env_int("WORKER_HEIGHT", 1920);
    cfg.compositor.webcam_height = env_int("WORKER_WEBCAM_HEIGHT", 576);
    cfg.compositor.game_height = env_int("WORKER_GAME_HEIGHT", 1344);
    cfg.compositor.fps = env_int("WORKER_FPS", 30);
    cfg.compositor.layout = env_or("WORKER_LAYOUT", "zalipalka");
    cfg.compositor.webcam_position = env_or("WORKER_WEBCAM_POSITION", "top"); // webcam first in vstack
    cfg.compositor.webcam_path = env_or("WORKER_WEBCAM_PATH", "");
    cfg.compositor.rounded_corners = env_bool("WORKER_ROUNDED_CORNERS", true);
    cfg.compositor.corner_radius = env_int("WORKER_CORNER_RADIUS", 32);
    cfg.compositor.shadow = env_bool("WORKER_WEBCAM_SHADOW", true);
    cfg.compositor.blur_background = false;

    cfg.subtitles.enabled = env_bool("WORKER_SUBTITLES", true);
    cfg.subtitles.font_name = env_or("WORKER_FONT_NAME", "Montserrat");
    cfg.subtitles.font_file = env_or("WORKER_FONT_FILE", "/worker/assets/fonts/Montserrat-Bold.ttf");
    cfg.subtitles.font_size = env_int("WORKER_SUBTITLE_FONT_SIZE", 28);
    cfg.subtitles.margin_v = env_int("WORKER_SUBTITLE_MARGIN_V", 96);
    cfg.subtitles.outline = env_int("WORKER_SUBTITLE_OUTLINE", 3);
    cfg.subtitles.shadow = 0;
    cfg.subtitles.primary_colour = env_or("WORKER_SUBTITLE_PRIMARY", "&H00FFFFFF");
    cfg.subtitles.outline_colour = env_or("WORKER_SUBTITLE_OUTLINE", "&H00000000");
    cfg.subtitles.back_colour = env_or("WORKER_SUBTITLE_BACK", "&H80000000");
    cfg.subtitles.alignment = env_int("WORKER_SUBTITLE_ALIGNMENT", 5); // center

    cfg.enhance.enabled = env_bool("WORKER_ENHANCE", false);
    cfg.enhance.real_esrgan = false;

    cfg.base_dir = env_or("WORKER_BASE_DIR", "/worker");
    cfg.resolve_paths();
    return cfg;
}

void apply_job_overrides(tiktokcliper::AppConfig& cfg, const json& job) {
    auto str = [&](const char* key, std::string& dst) {
        if (job.contains(key) && job[key].is_string()) dst = job[key].get<std::string>();
    };
    auto num = [&](const char* key, auto& dst) {
        if (job.contains(key) && job[key].is_number()) dst = job[key].get<typename std::remove_reference_t<decltype(dst)>>();
    };
    auto boolean = [&](const char* key, bool& dst) {
        if (job.contains(key) && job[key].is_boolean()) dst = job[key].get<bool>();
    };

    if (job.contains("layout")) str("layout", cfg.compositor.layout);
    if (job.contains("webcamPosition")) str("webcamPosition", cfg.compositor.webcam_position);
    if (job.contains("webcam_position")) str("webcam_position", cfg.compositor.webcam_position);
    num("width", cfg.compositor.width);
    num("height", cfg.compositor.height);
    num("gameHeight", cfg.compositor.game_height);
    num("game_height", cfg.compositor.game_height);
    num("camHeight", cfg.compositor.webcam_height);
    num("webcamHeight", cfg.compositor.webcam_height);
    num("webcam_height", cfg.compositor.webcam_height);
    num("fps", cfg.compositor.fps);
    boolean("roundedCorners", cfg.compositor.rounded_corners);
    boolean("rounded_corners", cfg.compositor.rounded_corners);
    num("cornerRadius", cfg.compositor.corner_radius);
    num("corner_radius", cfg.compositor.corner_radius);
    boolean("webcamShadow", cfg.compositor.shadow);
    boolean("webcam_shadow", cfg.compositor.shadow);

    if (job.contains("subtitles") && job["subtitles"].is_object()) {
        const auto& s = job["subtitles"];
        if (s.contains("enabled") && s["enabled"].is_boolean()) cfg.subtitles.enabled = s["enabled"].get<bool>();
        if (s.contains("fontName") && s["fontName"].is_string()) cfg.subtitles.font_name = s["fontName"].get<std::string>();
        if (s.contains("fontFile") && s["fontFile"].is_string()) cfg.subtitles.font_file = tiktokcliper::path_from_utf8(s["fontFile"].get<std::string>());
        if (s.contains("fontSize") && s["fontSize"].is_number_integer()) cfg.subtitles.font_size = s["fontSize"].get<int>();
        if (s.contains("primaryColour") && s["primaryColour"].is_string()) cfg.subtitles.primary_colour = s["primaryColour"].get<std::string>();
        if (s.contains("outlineColour") && s["outlineColour"].is_string()) cfg.subtitles.outline_colour = s["outlineColour"].get<std::string>();
        if (s.contains("backColour") && s["backColour"].is_string()) cfg.subtitles.back_colour = s["backColour"].get<std::string>();
        if (s.contains("outline") && s["outline"].is_number_integer()) cfg.subtitles.outline = s["outline"].get<int>();
        if (s.contains("marginV") && s["marginV"].is_number_integer()) cfg.subtitles.margin_v = s["marginV"].get<int>();
        if (s.contains("alignment") && s["alignment"].is_number_integer()) cfg.subtitles.alignment = s["alignment"].get<int>();
    }
}

std::string safe_id(std::string id);

json render_job(const json& job) {
    tiktokcliper::AppConfig cfg = make_config();
    apply_job_overrides(cfg, job);

    const std::string id = safe_id(job.value("id", "render"));
    const std::string gameplay = job.contains("gameplayPath") ? job["gameplayPath"].get<std::string>()
        : job.contains("inputPath") ? job["inputPath"].get<std::string>() : std::string{};
    const std::string output = job.contains("outputPath") ? job["outputPath"].get<std::string>()
        : job.contains("output_path") ? job["output_path"].get<std::string>() : std::string{};
    const std::string webcam = job.contains("webcamPath") ? job["webcamPath"].get<std::string>()
        : job.contains("webcam_path") ? job["webcam_path"].get<std::string>() : cfg.compositor.webcam_path.string();
    const std::string subtitles = job.contains("subtitlesPath") ? job["subtitlesPath"].get<std::string>()
        : job.contains("subtitles_path") ? job["subtitles_path"].get<std::string>() : std::string{};

    if (gameplay.empty()) throw std::runtime_error("gameplayPath/inputPath is required");
    if (output.empty()) throw std::runtime_error("outputPath/output_path is required");

    const fs::path gameplay_path = tiktokcliper::path_from_utf8(gameplay);
    const fs::path output_path = tiktokcliper::path_from_utf8(output);
    const fs::path webcam_path = tiktokcliper::path_from_utf8(webcam);
    const bool has_webcam = !webcam.empty() && fs::is_regular_file(webcam_path);

    // Enforce `zalipalka`: webcam top 576, gameplay bottom 1344 unless explicitly overridden.
    if (cfg.compositor.layout == "zalipalka" || cfg.compositor.layout == "stack") {
        if (cfg.compositor.width == 1080 && cfg.compositor.height == 1920 &&
            cfg.compositor.webcam_height == 576 && cfg.compositor.game_height == 1344) {
            // defaults already correct
        }
        cfg.compositor.webcam_position = job.value("webcamPosition", job.value("webcam_position", std::string("top")));
    }

    double duration = job.value("durationSec", job.value("duration_sec", 0.0));
    double start_sec = job.value("startSec", job.value("start_sec", 0.0));
    double end_sec = job.value("endSec", job.value("end_sec", 0.0));

    fs::path input_for_render = gameplay_path;
    const fs::path tmp_dir = cfg.paths.work / id;
    std::error_code ec;
    fs::create_directories(tmp_dir, ec);
    fs::create_directories(output_path.parent_path(), ec);

    // Optional trim first. For render-only jobs, pass pre-trimmed gameplayPath and durationSec.
    if (end_sec > start_sec) {
        duration = end_sec - start_sec;
        const fs::path trimmed = tmp_dir / "trimmed.mp4";
        std::string cut_error;
        std::atomic<bool> cancel{false};
        if (!tiktokcliper::Clipper::cut(gameplay_path, start_sec, end_sec, trimmed, cfg, &cancel, {}, &cut_error)) {
            throw std::runtime_error("Clipper::cut failed: " + cut_error);
        }
        input_for_render = trimmed;
    } else if (duration <= 0.0) {
        duration = tiktokcliper::probe_media_duration(gameplay_path);
    }

    const fs::path composed = tmp_dir / "composed.mp4";
    std::string compose_error;
    std::atomic<bool> cancel{false};
    const tiktokcliper::AppConfig render_cfg = cfg;
    if (!tiktokcliper::Compositor::compose(input_for_render,
                                           has_webcam ? &webcam_path : nullptr,
                                           duration, render_cfg, false, composed,
                                           &cancel, {}, &compose_error)) {
        throw std::runtime_error("Compositor::compose failed: " + compose_error);
    }

    fs::path final_video = composed;
    if (cfg.subtitles.enabled && !subtitles.empty() && fs::is_regular_file(tiktokcliper::path_from_utf8(subtitles))) {
        const fs::path burned = tmp_dir / "subtitled.mp4";
        std::string burn_error;
        if (tiktokcliper::Subtitler::burn(composed, tiktokcliper::path_from_utf8(subtitles), cfg,
                                          burned, &cancel, {}, &burn_error)) {
            final_video = burned;
        } else {
            throw std::runtime_error("Subtitler::burn failed: " + burn_error);
        }
    }

    fs::copy_file(final_video, output_path, fs::copy_options::overwrite_existing, ec);
    if (ec || !fs::is_regular_file(output_path) || fs::file_size(output_path, ec) == 0) {
        throw std::runtime_error("failed to write output: " + output_path.string());
    }

    return json{
        {"id", id},
        {"ok", true},
        {"outputPath", tiktokcliper::path_to_utf8(output_path)},
        {"durationSec", duration},
        {"width", cfg.compositor.width},
        {"height", cfg.compositor.height},
        {"gameHeight", cfg.compositor.game_height},
        {"webcamHeight", cfg.compositor.webcam_height},
        {"layout", cfg.compositor.layout},
        {"webcamPosition", cfg.compositor.webcam_position},
        {"warnings", json::array()},
        {"error", nullptr}};
}

json analyze_job(const json& job) {
    tiktokcliper::AppConfig cfg = make_config();
    cfg.llm.enabled = false; // offline worker
    apply_job_overrides(cfg, job);
    const std::string input = job.contains("inputPath") ? job["inputPath"].get<std::string>()
        : job.contains("gameplayPath") ? job["gameplayPath"].get<std::string>() : std::string{};
    if (input.empty()) throw std::runtime_error("inputPath/gameplayPath is required");
    const fs::path work = cfg.paths.work / job.value("id", "analyze");
    std::error_code ec;
    fs::create_directories(work, ec);
    std::atomic<bool> cancel{false};
    const auto result = tiktokcliper::Analyzer::analyze(tiktokcliper::path_from_utf8(input), cfg, work, {}, &cancel);
    json candidates = json::array();
    for (const auto& c : result.candidates) {
        candidates.push_back({
            {"start", c.start}, {"end", c.end}, {"score", c.score},
            {"audioScore", c.audio_score}, {"motionScore", c.motion_score},
            {"llmScore", c.llm_score}, {"reason", c.reason}, {"hook", c.hook},
            {"windowIndex", c.window_index}, {"semantic", c.semantic}});
    }
    json transcript = json::array();
    for (const auto& s : result.transcript) {
        transcript.push_back({{"start", s.start}, {"end", s.end}, {"text", s.text}});
    }
    return json{
        {"id", job.value("id", "analyze")},
        {"ok", result.ok},
        {"duration", result.duration},
        {"language", result.language},
        {"candidates", candidates},
        {"transcript", transcript},
        {"warnings", result.warnings},
        {"error", result.error.empty() ? json(nullptr) : json(result.error)}};
}


volatile std::sig_atomic_t g_stop = 0;
extern "C" void on_signal(int) { g_stop = 1; }

std::string safe_id(std::string id) {
    if (id.empty()) return "render";
    for (char& c : id) {
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') c = '_';
    }
    while (id.find("..") != std::string::npos) id.replace(id.find(".."), 2, "_");
    if (id.size() > 128) id.resize(128);
    return id;
}

std::string redis_field_string(const redisReply* field) {
    if (!field || !field->str) return {};
    return std::string(field->str, static_cast<std::size_t>(field->len));
}

int consume_streams() {
    const std::string redis_url = env_or("REDIS_URL", "redis://redis:6379/0");
    const std::string queue = env_or("WORKER_QUEUE", "tiktokcliper:jobs:render");
    const std::string results = env_or("WORKER_RESULT_QUEUE", "tiktokcliper:results");
    const std::string dead_letter = env_or("WORKER_DEAD_LETTER_QUEUE", "tiktokcliper:deadletter");
    const std::string group = env_or("WORKER_CONSUMER_GROUP", "tiktokcliper-workers");
    const std::string consumer = env_or("WORKER_CONSUMER_NAME", env_or("WORKER_CONSUMER", "cpp-worker-" + env_or("HOSTNAME", "local")));

    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);

    tiktokcliper::RedisStreamsClient redis(redis_url);
    redis.ensure_group(queue, group);
    LOG_INFO("C++ worker consuming Redis Streams ", queue, " group=", group, " consumer=", consumer);

    while (!g_stop) {
        redisReply* reply = redis.xreadgroup(queue, group, consumer);
        if (!reply) continue;
        if (reply->type != REDIS_REPLY_ARRAY) { redis.free_reply(reply); continue; }

        for (std::size_t si = 0; si < reply->elements && !g_stop; ++si) {
            redisReply* stream = reply->element[si];
            if (!stream || stream->type != REDIS_REPLY_ARRAY || stream->elements < 2) continue;
            redisReply* entries = stream->element[1];
            if (!entries || entries->type != REDIS_REPLY_ARRAY) continue;

            for (std::size_t ei = 0; ei < entries->elements && !g_stop; ++ei) {
                redisReply* entry = entries->element[ei];
                if (!entry || entry->type != REDIS_REPLY_ARRAY || entry->elements < 2) continue;
                const std::string id = redis_field_string(entry->element[0]);
                redisReply* fields = entry->element[1];
                std::string payload;
                if (fields && fields->type == REDIS_REPLY_ARRAY) {
                    for (std::size_t fi = 0; fi + 1 < fields->elements; fi += 2) {
                        if (redis_field_string(fields->element[fi]) == "payload") {
                            payload = redis_field_string(fields->element[fi + 1]);
                            break;
                        }
                    }
                }

                json result;
                try {
                    if (payload.empty()) throw std::runtime_error("missing payload field");
                    json job = json::parse(payload);
                    result = render_job(job);
                } catch (const std::exception& e) {
                    result = json{{"id", id}, {"ok", false}, {"error", e.what()}, {"warnings", json::array()}};
                }

                const std::string out = result.dump();
                redis.xadd(results, out);
                if (result.value("ok", false)) {
                    redis.xack(queue, group, id);
                } else {
                    redis.xadd(dead_letter, json{{"id", id}, {"payload", payload}, {"result", result}}.dump());
                    redis.xack(queue, group, id); // bounded attempts handled by backend retry/dead-letter policy
                }
            }
        }
        redis.free_reply(reply);
    }
    return 0;
}
void usage() {
    std::cerr
        << "TiktokCliperWorker\n"
        << "  render --job job.json [--output result.json]\n"
        << "  analyze --job job.json [--output result.json]\n"
        << "  render --input in.mp4 --output out.mp4 [--webcam cam.mp4] [--subtitles sub.ass]\n"
        << "  consume                         # Redis Streams XREADGROUP/XACK/XADD + dead-letter\n"
        << "Env: FFMPEG_BIN FFPROBE_BIN WORKER_INPUT_DIR WORKER_OUTPUT_DIR WORKER_MODEL_PATH WORKER_LAYOUT...\n"
        << "Redis: REDIS_URL WORKER_QUEUE WORKER_RESULT_QUEUE WORKER_DEAD_LETTER_QUEUE WORKER_CONSUMER_GROUP WORKER_CONSUMER_NAME\n";
}

std::string arg_value(int argc, char** argv, const std::string& key, const std::string& fallback = "") {
    for (int i = 1; i + 1 < argc; ++i) {
        if (argv[i] == key) return argv[i + 1];
    }
    return fallback;
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 2) { usage(); return 2; }
        const std::string command = argv[1];
        if (command == "--help" || command == "-h" || command == "help") { usage(); return 0; }
        if (command == "consume") return consume_streams();
        if (command != "render" && command != "analyze") {
            usage();
            return 2;
        }

        json job;
        const std::string job_file = arg_value(argc, argv, "--job");
        if (!job_file.empty()) {
            job = read_json_file(tiktokcliper::path_from_utf8(job_file));
        } else if (command == "render") {
            job = json{
                {"id", "cli"},
                {"gameplayPath", arg_value(argc, argv, "--input")},
                {"inputPath", arg_value(argc, argv, "--input")},
                {"webcamPath", arg_value(argc, argv, "--webcam")},
                {"subtitlesPath", arg_value(argc, argv, "--subtitles")},
                {"outputPath", arg_value(argc, argv, "--output")},
                {"durationSec", 0.0}};
        } else {
            job = json{{"id", "cli"}, {"inputPath", arg_value(argc, argv, "--input")}, {"gameplayPath", arg_value(argc, argv, "--input")}};
        }

        const json result = (command == "render") ? render_job(job) : analyze_job(job);
        const std::string out = arg_value(argc, argv, "--output");
        const std::string text = result.dump(2);
        if (!out.empty() && !(command == "render" && job_file.empty() && job.contains("outputPath") && out == job["outputPath"].get<std::string>())) {
            std::ofstream f(tiktokcliper::path_from_utf8(out), std::ios::binary);
            f << text;
        }
        std::cout << text << "\n";
        return result.value("ok", false) ? 0 : 1;
    } catch (const std::exception& e) {
        json err = json{{"ok", false}, {"error", e.what()}, {"warnings", json::array()}};
        std::cerr << err.dump(2) << "\n";
        return 1;
    }
}
