#include "task_manager.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <utility>

#include "clip_store.h"
#include "downloader.h"
#include "logger.h"
#include "pipeline.h"
#include "profile.h"
#include "util.h"

namespace tiktokcliper {

TaskManager::TaskManager(const AppConfig& config, ClipStore& store, Profile& profile)
    : config_(config), store_(store), profile_(profile) {}

TaskManager::~TaskManager() {
    shutdown();
}

std::string TaskManager::start(const std::string& url, std::string* error) {
    std::lock_guard<std::mutex> start_lock(start_mutex_);

    std::string url_error;
    const std::string normalized = normalize_video_url(url, &url_error);
    if (normalized.empty()) {
        if (error) *error = url_error.empty() ? "некорректная ссылка" : url_error;
        return {};
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (shutting_down_) {
            if (error) *error = "приложение завершает работу";
            return {};
        }
        if (current_.is_object() && current_.value("status", "") == "running") {
            if (error) *error = "уже выполняется другая задача; дождитесь завершения или отмените её";
            return {};
        }
    }

    // Join the previous finished worker outside the state lock.
    std::thread previous;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (worker_.joinable()) previous = std::move(worker_);
    }
    if (previous.joinable()) previous.join();

    const std::string job_id = format_timestamp_filename() + "_" + make_id(3);
    auto cancel_flag = std::make_shared<std::atomic<bool>>(false);
    const std::string now = iso8601_utc_now();
    nlohmann::json job = {
        {"id", job_id},
        {"url", normalized},
        {"status", "running"},
        {"stage", "Подготовка"},
        {"message", "запуск задачи"},
        {"percent", 0},
        {"created_at", now},
        {"started_at", now},
        {"updated_at", now},
        {"finished_at", ""},
        {"cancel_requested", false},
        {"warnings", nlohmann::json::array()},
        {"result", nullptr}};

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (current_.is_object() && current_.value("status", "") == "running") {
            if (error) *error = "уже выполняется другая задача";
            return {};
        }
        current_ = std::move(job);
        cancel_ = cancel_flag;
    }

    try {
        AppConfig config_copy = config_;
        worker_ = std::thread(&TaskManager::worker, this, job_id, normalized,
                              std::move(config_copy));
    } catch (const std::exception& ex) {
        std::lock_guard<std::mutex> lock(mutex_);
        current_["status"] = "failed";
        current_["message"] = std::string("не удалось запустить поток: ") + ex.what();
        current_["finished_at"] = iso8601_utc_now();
        if (error) *error = current_["message"].get<std::string>();
        return {};
    }
    LOG_INFO("Задача ", job_id, " запущена: ", normalized);
    return job_id;
}

bool TaskManager::cancel() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!current_.is_object() || current_.value("status", "") != "running") return false;
    if (cancel_) cancel_->store(true);
    current_["cancel_requested"] = true;
    current_["message"] = "отмена задачи...";
    current_["updated_at"] = iso8601_utc_now();
    LOG_INFO("Запрошена отмена задачи ", current_.value("id", ""));
    return true;
}

nlohmann::json TaskManager::status() const {
    std::lock_guard<std::mutex> lock(mutex_);
    nlohmann::json history = nlohmann::json::array();
    for (const auto& item : history_) history.push_back(item);
    return {
        {"busy", current_.is_object() && current_.value("status", "") == "running"},
        {"current", current_},
        {"history", std::move(history)}};
}

nlohmann::json TaskManager::history() const {
    std::lock_guard<std::mutex> lock(mutex_);
    nlohmann::json result = nlohmann::json::array();
    for (const auto& item : history_) result.push_back(item);
    return result;
}

bool TaskManager::busy() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return current_.is_object() && current_.value("status", "") == "running";
}

void TaskManager::worker(std::string job_id, std::string url, AppConfig config) {
    std::shared_ptr<std::atomic<bool>> cancel = cancel_;
    auto progress = [this, job_id](int percent, const std::string& stage,
                                   const std::string& detail) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!current_.is_object() || current_.value("id", "") != job_id) return;
        if (current_.value("status", "") != "running") return;
        current_["percent"] = std::clamp(percent, 0, 100);
        current_["stage"] = stage;
        current_["message"] = detail;
        current_["updated_at"] = iso8601_utc_now();
    };

    PipelineResult result;
    try {
        result = Pipeline::run(url, config, job_id, store_, profile_, progress,
                               cancel ? cancel.get() : nullptr);
    } catch (const std::exception& ex) {
        result.ok = false;
        result.error = std::string("исключение в пайплайне: ") + ex.what();
        LOG_ERROR(result.error);
    } catch (...) {
        result.ok = false;
        result.error = "неизвестное исключение в пайплайне";
        LOG_ERROR(result.error);
    }

    const bool cancelled = result.cancelled || (cancel && cancel->load());
    std::string status = "failed";
    if (cancelled) {
        status = "cancelled";
    } else if (result.ok) {
        status = "completed";
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (!current_.is_object() || current_.value("id", "") != job_id) return;
    current_["status"] = status;
    current_["finished_at"] = iso8601_utc_now();
    current_["updated_at"] = current_["finished_at"];
    if (status == "completed") current_["percent"] = 100;
    current_["warnings"] = result.warnings;
    current_["result"] = {
        {"clips_created", result.clips_created},
        {"meta", result.meta}};
    if (!result.error.empty()) current_["error"] = result.error;

    if (status == "completed") {
        current_["stage"] = "Готово";
        current_["message"] = "создано клипов: " + std::to_string(result.clips_created);
    } else if (status == "cancelled") {
        current_["stage"] = "Отменено";
        current_["message"] = "задача отменена пользователем";
    } else {
        current_["stage"] = "Ошибка";
        current_["message"] = result.error.empty() ? "задача завершилась с ошибкой"
                                                   : result.error;
    }

    history_.push_front(current_);
    while (history_.size() > 12) history_.pop_back();
    LOG_INFO("Задача ", job_id, " завершена: ", status,
             " (клипов ", result.clips_created, ")");
}

void TaskManager::shutdown() {
    std::shared_ptr<std::atomic<bool>> cancel;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (shutting_down_) return;
        shutting_down_ = true;
        cancel = cancel_;
        if (current_.is_object() && current_.value("status", "") == "running") {
            current_["message"] = "завершение приложения...";
        }
    }
    if (cancel) cancel->store(true);
    if (worker_.joinable()) worker_.join();
}

} // namespace tiktokcliper
