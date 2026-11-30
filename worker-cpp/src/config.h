#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace tiktokcliper {

struct NormalizedRect {
    double x = 0.0;
    double y = 0.0;
    double w = 0.0;
    double h = 0.0;
    bool valid = false;
};

struct ServerConfig {
    std::string host = "127.0.0.1";
    int port = 8080;
    int http_threads = 8;
    bool open_browser = false;
};

struct PathsConfig {
    std::filesystem::path output = "output";
    std::filesystem::path work = "work";
    std::filesystem::path cache = "cache";
    std::filesystem::path models = "models";
    std::filesystem::path assets = "assets";
    std::filesystem::path cover_templates = "assets/cover_templates";
    std::filesystem::path fonts = "assets/fonts";
    std::filesystem::path log_file = "output/logs/tiktokcliper.log";
    std::filesystem::path profile_file = "output/profile.json";
    std::filesystem::path clips_file = "output/clips.json";
};

struct BinariesConfig {
    std::string yt_dlp = "yt-dlp";
    std::string ffmpeg = "ffmpeg";
    std::string ffprobe = "ffprobe";
    std::string real_esrgan = "real-esrgan-ncnn-vulkan";
};

struct DownloaderConfig {
    // Prefer H.264/VP9: the bundled FFmpeg has no software AV1 decoder, so an
    // AV1-only source would yield zero motion signal (audio/LLM still work).
    std::string format =
        "bestvideo[vcodec^=avc1][height<=1080]+bestaudio/"
        "bestvideo[vcodec!^=av01][height<=1080]+bestaudio/"
        "best[height<=1080]/best";
    bool write_subs = false;
    bool write_chat = false;
    std::string cookies_file;
    std::string cookies_from_browser;
    std::string proxy;
    int retries = 10;
    int timeout_sec = 0; // 0 = no hard timeout
    std::vector<std::string> extra_args;
};

struct AnalyzerConfig {
    double window_sec = 30.0;
    double step_sec = 5.0;
    double padding_sec = 5.0;
    double min_score = 7.0;
    double min_clip_sec = 8.0;
    int max_clips = 30;
    int llm_max_windows = 0; // 0 = analyze every window with speech
    double weight_audio = 0.25;
    double weight_motion = 0.25;
    double weight_llm = 0.50;
    int motion_sample_fps = 5;
    int motion_width = 320;
    int motion_height = 180;
    int audio_sample_rate = 16000;
};

struct LlmConfig {
    bool enabled = true;
    std::string provider = "ollama"; // ollama | openai
    std::string base_url = "http://127.0.0.1:11434";
    std::string model = "qwen2.5:7b";
    std::string api_key;
    int timeout_sec = 120;
    int connect_timeout_sec = 5;
    int batch_size = 8;
    double temperature = 0.2;
    int max_input_chars = 1800;
};

struct WhisperConfig {
    bool enabled = true;
    std::filesystem::path model = "models/ggml-large-v3.bin";
    std::string language = "auto"; // auto | ru | en
    int threads = 0;               // 0 = hardware_concurrency
    bool use_gpu = false;
    int chunk_sec = 900;           // bounded RAM, one model load per VOD
    int overlap_sec = 5;
    bool translate_unknown_to_english = true;
};

struct ClipperConfig {
    bool reencode_fallback = true;
    std::string preset = "veryfast";
    int crf = 20;
};

struct CompositorConfig {
    int width = 1080;
    int height = 1920;
    int webcam_height = 576;         // top 30%
    int game_height = 1344;          // bottom 70%
    std::string layout = "zalipalka"; // zalipalka | stack | overlay | crop | auto
    std::string webcam_position = "top"; // top | bottom; zalipalka uses top by reference
    int fps = 30;
    NormalizedRect webcam_bbox;
    std::filesystem::path webcam_path; // optional separate webcam recording
    bool blur_background = false;
    bool rounded_corners = true;
    int corner_radius = 32;
    bool shadow = true;
};

struct SubtitlesConfig {
    bool enabled = true;
    std::string font_name = "Montserrat";
    std::filesystem::path font_file = "assets/fonts/Montserrat-Bold.ttf";
    int font_size = 28;
    int margin_v = 96;
    int max_chars = 34;
    int outline = 3;
    int shadow = 0;
    int alignment = 5; // libass center
    std::string primary_colour = "&H00FFFFFF";
    std::string outline_colour = "&H00000000";
    std::string back_colour = "&H80000000";
};

struct CoverConfig {
    bool enabled = true;
    int width = 1080;
    int height = 1440;
    std::filesystem::path template_path = "assets/cover_templates/template_01.png";
    std::filesystem::path font_file = "assets/fonts/Montserrat-Bold.ttf";
    std::string font_name = "Montserrat";
};

struct EnhanceConfig {
    bool enabled = true;
    bool real_esrgan = true;
    std::string filter_chain =
        "hqdn3d=4:3:6:4.5,unsharp=5:5:1.2:5:5:0.0,eq=contrast=1.05:saturation=1.1";
    int upscale_factor = 2;
};

struct ProfileConfig {
    std::string name = "TikTok Clipper";
    std::string tiktok_nick = "@tiktokcliper";
    std::filesystem::path avatar;
};

struct AppConfig {
    ServerConfig server;
    PathsConfig paths;
    BinariesConfig binaries;
    DownloaderConfig downloader;
    AnalyzerConfig analyzer;
    LlmConfig llm;
    WhisperConfig whisper;
    ClipperConfig clipper;
    CompositorConfig compositor;
    SubtitlesConfig subtitles;
    CoverConfig cover;
    EnhanceConfig enhance;
    ProfileConfig profile;

    std::filesystem::path base_dir;
    std::filesystem::path config_file;

    static std::optional<AppConfig> load(const std::filesystem::path& file, std::string* error);
    bool validate(std::string* error) const;
    void resolve_paths();
    nlohmann::json to_json() const;

    std::filesystem::path resolve(const std::filesystem::path& path) const;
};

} // namespace tiktokcliper
