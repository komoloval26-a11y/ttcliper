#include "clip_store.h"

#include <algorithm>
#include <utility>

#include "logger.h"
#include "util.h"

namespace tiktokcliper {

ClipStore::ClipStore(std::filesystem::path file, std::filesystem::path output_dir)
    : file_(std::move(file)), output_dir_(std::move(output_dir)) {}

void ClipStore::load() {
    std::lock_guard<std::mutex> lock(mutex_);
    nlohmann::json root;
    if (!read_json_file(file_, root, nullptr)) {
        clips_ = nlohmann::json::array();
        return;
    }

    const nlohmann::json* source = nullptr;
    if (root.is_array()) {
        source = &root;
    } else if (root.is_object() && root.contains("clips") && root["clips"].is_array()) {
        source = &root["clips"];
    }
    if (!source) {
        LOG_WARN("clips.json имеет неожидаемый формат — начинаю с пустого списка");
        clips_ = nlohmann::json::array();
        return;
    }

    clips_ = nlohmann::json::array();
    for (const auto& item : *source) {
        if (!item.is_object()) continue;
        nlohmann::json clip = item;
        if (!clip.contains("id") || !clip["id"].is_string() ||
            clip["id"].get<std::string>().empty()) {
            clip["id"] = make_id(8);
        }
        if (!clip.contains("created_at") || !clip["created_at"].is_string()) {
            clip["created_at"] = iso8601_utc_now();
        }
        clips_.push_back(std::move(clip));
    }

    std::stable_sort(clips_.begin(), clips_.end(),
        [](const nlohmann::json& a, const nlohmann::json& b) {
            return a.value("created_at", "") > b.value("created_at", "");
        });
    LOG_INFO("Загружено клипов из clips.json: ", clips_.size());
}

nlohmann::json ClipStore::add(nlohmann::json clip) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!clip.is_object()) clip = nlohmann::json::object();
    if (!clip.contains("created_at") || !clip["created_at"].is_string()) {
        clip["created_at"] = iso8601_utc_now();
    }

    std::string id = clip.value("id", "");
    auto id_exists = [&](const std::string& candidate) {
        return std::any_of(clips_.begin(), clips_.end(), [&](const nlohmann::json& item) {
            return item.value("id", "") == candidate;
        });
    };
    if (id.empty() || id_exists(id)) {
        do {
            id = make_id(8);
        } while (id_exists(id));
    }
    clip["id"] = id;

    clips_.insert(clips_.begin(), clip);
    if (!save_locked()) {
        LOG_WARN("Клип добавлен в память, но clips.json не сохранён");
    }
    return clip;
}

nlohmann::json ClipStore::list() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return clips_;
}

std::optional<nlohmann::json> ClipStore::get(const std::string& id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& clip : clips_) {
        if (clip.value("id", "") == id) return nlohmann::json(clip);
    }
    return std::nullopt;
}

bool ClipStore::remove(const std::string& id, std::string* error) {
    std::vector<std::filesystem::path> files;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = std::find_if(clips_.begin(), clips_.end(),
            [&](const nlohmann::json& clip) { return clip.value("id", "") == id; });
        if (it == clips_.end()) {
            if (error) *error = "клип не найден";
            return false;
        }

        auto add_file = [&](const char* key) {
            const std::string name = it->value(key, "");
            if (name.empty()) return;
            const auto path = output_dir_ / path_from_utf8(name).filename();
            if (is_subpath(path, output_dir_)) files.push_back(path);
        };
        add_file("file");
        add_file("cover");

        nlohmann::json removed = *it;
        const auto position = it - clips_.begin();
        clips_.erase(it);
        if (!save_locked()) {
            clips_.insert(clips_.begin() + position, std::move(removed));
            if (error) *error = "не удалось сохранить clips.json";
            return false;
        }
    }

    std::error_code ec;
    for (const auto& path : files) {
        std::filesystem::remove(path, ec);
        if (ec) {
            LOG_WARN("Не удалось удалить файл клипа ", path_to_utf8(path), ": ", ec.message());
            ec.clear();
        }
    }
    return true;
}

std::size_t ClipStore::size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return clips_.size();
}

bool ClipStore::save_locked() {
    std::string error;
    if (!write_json_file(file_, clips_, &error)) {
        LOG_WARN("clips.json: ", error);
        return false;
    }
    return true;
}

} // namespace tiktokcliper
