#include "web_server.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <string_view>
#include <utility>
#include <vector>

#include <httplib.h>
#include <nlohmann/json.hpp>

#include "clip_store.h"
#include "embedded_web.h"
#include "logger.h"
#include "process_runner.h"
#include "profile.h"
#include "task_manager.h"
#include "util.h"
#include "version.h"

namespace tiktokcliper {
namespace {

using nlohmann::json;

void json_response(httplib::Response& res, const json& body, int status = 200) {
    res.status = status;
    res.set_content(body.dump(2), "application/json; charset=utf-8");
}

void error_response(httplib::Response& res, int status, const std::string& message) {
    json_response(res, {{"ok", false}, {"error", message}}, status);
}

bool parse_json_body(const httplib::Request& req, httplib::Response& res, json& body) {
    if (req.body.empty()) {
        error_response(res, 400, "пустое тело запроса");
        return false;
    }
    try {
        body = json::parse(req.body);
    } catch (const std::exception& ex) {
        error_response(res, 400, std::string("некорректный JSON: ") + ex.what());
        return false;
    }
    if (!body.is_object()) {
        error_response(res, 400, "ожидался JSON-объект");
        return false;
    }
    return true;
}

std::string mime_for(const std::filesystem::path& path) {
    const std::string ext = to_lower(path.extension().string());
    if (ext == ".mp4" || ext == ".m4v") return "video/mp4";
    if (ext == ".webm") return "video/webm";
    if (ext == ".mkv") return "video/x-matroska";
    if (ext == ".mov") return "video/quicktime";
    if (ext == ".png") return "image/png";
    if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
    if (ext == ".webp") return "image/webp";
    if (ext == ".gif") return "image/gif";
    if (ext == ".srt") return "text/plain; charset=utf-8";
    if (ext == ".json") return "application/json; charset=utf-8";
    if (ext == ".html") return "text/html; charset=utf-8";
    return "application/octet-stream";
}

bool serve_file(const std::filesystem::path& path,
                httplib::Response& res,
                const std::string& download_name = {}) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) return false;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec) return false;

    if (!download_name.empty()) {
        res.set_header("Content-Disposition", "attachment; filename=\"" + download_name + "\"");
    }
    res.set_header("Accept-Ranges", "bytes");
    res.set_header("Cache-Control", "public, max-age=3600");
    res.set_content_provider(size, mime_for(path),
        [path](std::size_t offset, std::size_t length, httplib::DataSink& sink) {
            std::ifstream input(path, std::ios::binary);
            if (!input) return false;
            input.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
            std::vector<char> buffer(64 * 1024);
            std::size_t remaining = length;
            while (remaining > 0) {
                const std::size_t chunk = std::min(buffer.size(), remaining);
                input.read(buffer.data(), static_cast<std::streamsize>(chunk));
                const auto got = static_cast<std::size_t>(input.gcount());
                if (got == 0) return false;
                if (!sink.write(buffer.data(), got)) return false;
                remaining -= got;
            }
            return true;
        });
    return true;
}

void decorate_clip(json& clip) {
    const std::string id = clip.value("id", "");
    const std::string file = clip.value("file", "");
    const std::string cover = clip.value("cover", "");
    if (!file.empty()) clip["video_url"] = "/media/" + file;
    if (!cover.empty()) clip["cover_url"] = "/media/" + cover;
    if (!id.empty()) clip["download_url"] = "/api/clips/" + id + "/download";
}

bool safe_media_name(const std::string& name) {
    if (name.empty() || name == "." || name == "..") return false;
    if (name.find("..") != std::string::npos) return false;
    if (name.find('/') != std::string::npos || name.find('\\') != std::string::npos) {
        return false;
    }
    return true;
}

json binary_check(const std::string& name) {
    const auto path = find_executable(name);
    return {
        {"ok", path.has_value()},
        {"configured", name},
        {"path", path ? path_to_utf8(*path) : ""}};
}

} // namespace

WebServer::WebServer(const AppConfig& config,
                     TaskManager& tasks,
                     ClipStore& store,
                     Profile& profile)
    : config_(config), tasks_(tasks), store_(store), profile_(profile) {}

WebServer::~WebServer() {
    stop();
}

std::string WebServer::url() const {
    std::string host = config_.server.host;
    if (host.empty() || host == "0.0.0.0") host = "127.0.0.1";
    return "http://" + host + ":" + std::to_string(config_.server.port);
}

bool WebServer::start(std::string* error) {
    if (server_) return true;
    server_ = std::make_unique<httplib::Server>();
    server_->set_payload_max_length(16 * 1024 * 1024);
    server_->set_read_timeout(30, 0);
    server_->set_write_timeout(30, 0);
    if (config_.server.http_threads > 0) {
        const std::size_t threads = static_cast<std::size_t>(config_.server.http_threads);
        server_->new_task_queue = [threads] { return new httplib::ThreadPool(threads); };
    }

    server_->set_logger([](const httplib::Request& req, const httplib::Response& res) {
        LOG_DEBUG("HTTP ", req.method, ' ', req.path, " -> ", res.status);
    });
    server_->set_error_handler([](const httplib::Request& req, httplib::Response& res) {
        if (res.status == 404 && !starts_with(req.path, "/api/")) {
            res.set_content(
                "<!doctype html><meta charset=\"utf-8\"><title>404</title>"
                "<body style=\"background:#0b0b0f;color:#eee;font-family:system-ui;"
                "padding:48px\"><h1>404</h1><p>Страница не найдена. "
                "<a style=\"color:#25f4ee\" href=\"/\">На главную</a></p>",
                "text/html; charset=utf-8");
            return;
        }
        if (res.body.empty()) {
            res.set_content(json{{"ok", false}, {"error", "not found"}}.dump(),
                            "application/json; charset=utf-8");
        }
    });
    server_->set_exception_handler([](const httplib::Request&, httplib::Response& res,
                                      std::exception_ptr ep) {
        std::string message = "внутренняя ошибка сервера";
        try {
            if (ep) std::rethrow_exception(ep);
        } catch (const std::exception& ex) {
            message = ex.what();
        } catch (...) {
        }
        res.status = 500;
        res.set_content(json{{"ok", false}, {"error", message}}.dump(),
                        "application/json; charset=utf-8");
    });

    register_routes();

    if (!server_->bind_to_port(config_.server.host, config_.server.port)) {
        if (error) {
            *error = "не удалось занять " + config_.server.host + ":" +
                     std::to_string(config_.server.port) +
                     " (порт занят или запрещён)";
        }
        server_.reset();
        return false;
    }

    running_ = true;
    thread_ = std::thread([this] {
        const bool ok = server_->listen_after_bind();
        if (!ok) LOG_ERROR("HTTP-сервер завершился с ошибкой");
        running_ = false;
    });
    LOG_INFO("Веб-интерфейс: ", url());
    return true;
}

void WebServer::stop() {
    if (server_) server_->stop();
    if (thread_.joinable()) thread_.join();
    running_ = false;
}

void WebServer::register_routes() {
    auto& server = *server_;

    server.Get("/", [](const httplib::Request&, httplib::Response& res) {
        res.set_content(std::string(kEmbeddedWebIndex), "text/html; charset=utf-8");
    });
    server.Get("/index.html", [](const httplib::Request&, httplib::Response& res) {
        res.set_content(std::string(kEmbeddedWebIndex), "text/html; charset=utf-8");
    });
    server.Get("/favicon.ico", [](const httplib::Request&, httplib::Response& res) {
        res.status = 204;
    });

    server.Get("/api/status", [this](const httplib::Request&, httplib::Response& res) {
        json status = tasks_.status();
        status["app"] = "TiktokCliper";
        status["version"] = TIKTOKCLIPER_VERSION;
        status["url"] = url();
        status["clips_count"] = store_.size();
        status["server_time"] = iso8601_utc_now();
        json_response(res, status);
    });

    server.Post("/api/process", [this](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!parse_json_body(req, res, body)) return;
        const std::string url = trim(body.value("url", ""));
        if (url.empty()) {
            error_response(res, 400, "поле url обязательно");
            return;
        }
        std::string error;
        const std::string job_id = tasks_.start(url, &error);
        if (job_id.empty()) {
            error_response(res, tasks_.busy() ? 409 : 400, error);
            return;
        }
        json_response(res, {{"ok", true}, {"job_id", job_id}}, 202);
    });

    server.Post("/api/cancel", [this](const httplib::Request&, httplib::Response& res) {
        if (!tasks_.cancel()) {
            error_response(res, 409, "нет активной задачи");
            return;
        }
        json_response(res, {{"ok", true}, {"message", "отмена запрошена"}});
    });

    server.Get("/api/jobs", [this](const httplib::Request&, httplib::Response& res) {
        json_response(res, {{"jobs", tasks_.history()}});
    });

    server.Get("/api/clips", [this](const httplib::Request& req, httplib::Response& res) {
        const json all = store_.list();
        std::size_t limit = 500;
        if (req.has_param("limit")) {
            try {
                limit = static_cast<std::size_t>(
                    std::clamp(std::stoi(req.get_param_value("limit")), 1, 500));
            } catch (...) {
            }
        }
        json clips = json::array();
        for (const auto& clip : all) {
            if (clips.size() >= limit) break;
            json copy = clip;
            decorate_clip(copy);
            clips.push_back(std::move(copy));
        }
        json_response(res, {{"ok", true}, {"count", clips.size()}, {"clips", clips}});
    });

    server.Get(R"(/api/clips/([A-Za-z0-9_\-]+))",
        [this](const httplib::Request& req, httplib::Response& res) {
            const std::string id = req.matches[1].str();
            auto clip = store_.get(id);
            if (!clip) {
                error_response(res, 404, "клип не найден");
                return;
            }
            decorate_clip(*clip);
            json_response(res, *clip);
        });

    server.Delete(R"(/api/clips/([A-Za-z0-9_\-]+))",
        [this](const httplib::Request& req, httplib::Response& res) {
            const std::string id = req.matches[1].str();
            auto clip = store_.get(id);
            if (!clip) {
                error_response(res, 404, "клип не найден");
                return;
            }
            std::string error;
            if (!store_.remove(id, &error)) {
                error_response(res, 500, error);
                return;
            }
            profile_.remove_clip(id);
            json_response(res, {{"ok", true}, {"id", id}});
        });

    server.Get(R"(/api/clips/([A-Za-z0-9_\-]+)/download)",
        [this](const httplib::Request& req, httplib::Response& res) {
            const std::string id = req.matches[1].str();
            auto clip = store_.get(id);
            if (!clip) {
                error_response(res, 404, "клип не найден");
                return;
            }
            const std::string name = clip->value("file", "");
            if (!safe_media_name(name)) {
                error_response(res, 404, "файл клипа не указан");
                return;
            }
            const auto path = config_.paths.output / path_from_utf8(name);
            if (!is_subpath(path, config_.paths.output) || !serve_file(path, res, name)) {
                error_response(res, 404, "файл клипа не найден");
            }
        });

    server.Get("/api/profile", [this](const httplib::Request&, httplib::Response& res) {
        json_response(res, profile_.to_json());
    });

    auto update_profile = [this](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!parse_json_body(req, res, body)) return;
        std::string error;
        if (!profile_.update(body, &error)) {
            error_response(res, 400, error);
            return;
        }
        json_response(res, profile_.to_json());
    };
    server.Put("/api/profile", update_profile);
    server.Post("/api/profile", update_profile);

    server.Get("/api/profile/avatar", [this](const httplib::Request&, httplib::Response& res) {
        const auto path = profile_.get_avatar_placeholder();
        if (path.empty() || !serve_file(path, res)) {
            error_response(res, 404, "аватар не найден");
        }
    });

    server.Get("/api/health", [this](const httplib::Request&, httplib::Response& res) {
        json checks = json::object();
        checks["yt_dlp"] = binary_check(config_.binaries.yt_dlp);
        checks["ffmpeg"] = binary_check(config_.binaries.ffmpeg);
        checks["ffprobe"] = binary_check(config_.binaries.ffprobe);

        const bool whisper_model = std::filesystem::is_regular_file(config_.whisper.model);
        checks["whisper"] = {
            {"ok", !config_.whisper.enabled || whisper_model},
            {"enabled", config_.whisper.enabled},
            {"model", path_to_utf8(config_.whisper.model)},
            {"model_exists", whisper_model},
            {"model_size", whisper_model ? file_size_safe(config_.whisper.model) : 0},
#ifdef TIKTOKCLIPER_NO_WHISPER
            {"built", false}
#else
            {"built", true}
#endif
        };
        checks["llm"] = {
            {"ok", true},
            {"enabled", config_.llm.enabled},
            {"provider", config_.llm.provider},
            {"model", config_.llm.model},
            {"base_url", config_.llm.base_url},
            {"has_api_key", !config_.llm.api_key.empty()}};
        checks["real_esrgan"] = {
            {"ok", true},
            {"enabled", config_.enhance.enabled && config_.enhance.real_esrgan},
            {"path", path_to_utf8(find_executable(config_.binaries.real_esrgan).value_or(
                std::filesystem::path{}))}};

        std::string output_error;
        const bool output_ok = ensure_directory(config_.paths.output, &output_error);
        checks["output"] = {
            {"ok", output_ok},
            {"path", path_to_utf8(config_.paths.output)},
            {"error", output_error}};

        const bool required_ok =
            checks["yt_dlp"].value("ok", false) &&
            checks["ffmpeg"].value("ok", false) &&
            output_ok &&
            (!config_.whisper.enabled || whisper_model);
        json_response(res, {
            {"ok", required_ok},
            {"version", TIKTOKCLIPER_VERSION},
            {"checks", checks},
            {"server_time", iso8601_utc_now()}});
    });

    server.Get("/api/config", [this](const httplib::Request&, httplib::Response& res) {
        json cfg = config_.to_json();
        cfg["analyzer"]["window_sec"] = config_.analyzer.window_sec;
        cfg["analyzer"]["step_sec"] = config_.analyzer.step_sec;
        cfg["analyzer"]["padding_sec"] = config_.analyzer.padding_sec;
        cfg["analyzer"]["min_clip_sec"] = config_.analyzer.min_clip_sec;
        cfg["analyzer"]["llm_max_windows"] = config_.analyzer.llm_max_windows;
        cfg["analyzer"]["motion_sample_fps"] = config_.analyzer.motion_sample_fps;
        cfg["compositor"] = {
            {"width", config_.compositor.width},
            {"height", config_.compositor.height},
            {"game_height", config_.compositor.game_height},
            {"webcam_height", config_.compositor.webcam_height},
            {"layout", config_.compositor.layout},
            {"webcam_position", config_.compositor.webcam_position},
            {"fps", config_.compositor.fps}};
        cfg["subtitles"] = {
            {"enabled", config_.subtitles.enabled},
            {"font_name", config_.subtitles.font_name},
            {"max_chars", config_.subtitles.max_chars}};
        cfg["cover"] = {
            {"enabled", config_.cover.enabled},
            {"width", config_.cover.width},
            {"height", config_.cover.height}};
        cfg["enhance"] = {
            {"enabled", config_.enhance.enabled},
            {"real_esrgan", config_.enhance.real_esrgan}};
        cfg["llm"]["has_api_key"] = !config_.llm.api_key.empty();
        cfg["whisper"]["model_exists"] =
            std::filesystem::is_regular_file(config_.whisper.model);
        cfg["paths"]["output"] = path_to_utf8(config_.paths.output);
        cfg["paths"]["work"] = path_to_utf8(config_.paths.work);
        cfg["paths"]["cache"] = path_to_utf8(config_.paths.cache);
        cfg["paths"]["models"] = path_to_utf8(config_.paths.models);
        json_response(res, cfg);
    });

    server.Get("/api/logs", [this](const httplib::Request& req, httplib::Response& res) {
        int lines = 200;
        if (req.has_param("lines")) {
            try {
                lines = std::clamp(std::stoi(req.get_param_value("lines")), 10, 2000);
            } catch (...) {
            }
        }
        const auto text = read_text_file(config_.paths.log_file);
        if (!text) {
            json_response(res, {{"ok", true}, {"lines", json::array()}});
            return;
        }
        const auto parts = split(*text, '\n');
        json result = json::array();
        const std::size_t start = parts.size() > static_cast<std::size_t>(lines)
            ? parts.size() - static_cast<std::size_t>(lines) : 0;
        for (std::size_t i = start; i < parts.size(); ++i) {
            if (!parts[i].empty()) result.push_back(parts[i]);
        }
        json_response(res, {{"ok", true}, {"lines", result}});
    });

    server.Get(R"(/media/([^/]+))", [this](const httplib::Request& req,
                                           httplib::Response& res) {
        const std::string name = req.matches[1].str();
        if (!safe_media_name(name)) {
            error_response(res, 400, "некорректное имя файла");
            return;
        }
        const auto path = config_.paths.output / path_from_utf8(name);
        if (!is_subpath(path, config_.paths.output) || !serve_file(path, res)) {
            error_response(res, 404, "файл не найден");
        }
    });
}

} // namespace tiktokcliper
