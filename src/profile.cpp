#include "profile.h"

#include <algorithm>
#include <cmath>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "logger.h"
#include "text_render.h"
#include "util.h"

namespace tiktokcliper {
namespace {

std::string first_utf8_character(std::string_view text) {
    if (text.empty()) return "T";
    const auto c = static_cast<unsigned char>(text.front());
    std::size_t length = 1;
    if ((c & 0xE0u) == 0xC0u) length = 2;
    else if ((c & 0xF0u) == 0xE0u) length = 3;
    else if ((c & 0xF8u) == 0xF0u) length = 4;
    return std::string(text.substr(0, std::min(length, text.size())));
}

} // namespace

Profile::Profile(const std::filesystem::path& file,
                 const ProfileConfig& defaults,
                 const std::filesystem::path& output_dir,
                 const std::vector<std::filesystem::path>& font_candidates)
    : file_(file),
      output_dir_(output_dir),
      avatar_path_(defaults.avatar.empty() ? output_dir / "avatar.png" : defaults.avatar),
      font_candidates_(font_candidates) {
    data_ = {
        {"name", defaults.name},
        {"tiktok_nick", defaults.tiktok_nick},
        {"avatar", path_to_utf8(avatar_path_)},
        {"clips", nlohmann::json::array()}};
}

bool Profile::load() {
    std::lock_guard<std::mutex> lock(mutex_);
    nlohmann::json loaded;
    std::string error;
    if (!read_json_file(file_, loaded, &error)) {
        if (std::filesystem::exists(file_)) {
            LOG_WARN("Профиль: ", error, " — создаю новый");
        }
        save_locked();
        return true;
    }
    if (!loaded.is_object()) {
        LOG_WARN("Профиль повреждён — создаю новый");
        save_locked();
        return true;
    }
    if (loaded.contains("name") && loaded["name"].is_string()) {
        data_["name"] = loaded["name"];
    }
    if (loaded.contains("tiktok_nick") && loaded["tiktok_nick"].is_string()) {
        data_["tiktok_nick"] = loaded["tiktok_nick"];
    }
    if (loaded.contains("avatar") && loaded["avatar"].is_string() &&
        !loaded["avatar"].get<std::string>().empty()) {
        data_["avatar"] = loaded["avatar"];
    }
    if (loaded.contains("clips") && loaded["clips"].is_array()) {
        nlohmann::json clips = nlohmann::json::array();
        for (const auto& clip : loaded["clips"]) {
            if (clips.size() >= 20) break;
            if (clip.is_object()) clips.push_back(clip);
        }
        data_["clips"] = std::move(clips);
    }
    save_locked();
    return true;
}

bool Profile::save() {
    std::lock_guard<std::mutex> lock(mutex_);
    return save_locked();
}

bool Profile::save_locked() {
    std::string error;
    if (!write_json_file(file_, data_, &error)) {
        LOG_WARN("Не удалось сохранить профиль: ", error);
        return false;
    }
    return true;
}

void Profile::add_clip(const nlohmann::json& clip) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!data_.contains("clips") || !data_["clips"].is_array()) {
        data_["clips"] = nlohmann::json::array();
    }
    auto& clips = data_["clips"];
    clips.insert(clips.begin(), clip);
    while (clips.size() > 20) {
        clips.erase(clips.end() - 1);
    }
    save_locked();
}

bool Profile::remove_clip(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!data_.contains("clips") || !data_["clips"].is_array()) return false;
    auto& clips = data_["clips"];
    auto it = std::find_if(clips.begin(), clips.end(),
        [&](const nlohmann::json& clip) { return clip.value("id", "") == id; });
    if (it == clips.end()) return false;
    clips.erase(it);
    save_locked();
    return true;
}

bool Profile::update(const nlohmann::json& patch, std::string* error) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!patch.is_object()) {
        if (error) *error = "профиль должен быть JSON-объектом";
        return false;
    }
    if (patch.contains("name")) {
        if (!patch["name"].is_string()) {
            if (error) *error = "name должен быть строкой";
            return false;
        }
        data_["name"] = truncate_utf8(patch["name"].get<std::string>(), 120);
    }
    if (patch.contains("tiktok_nick")) {
        if (!patch["tiktok_nick"].is_string()) {
            if (error) *error = "tiktok_nick должен быть строкой";
            return false;
        }
        data_["tiktok_nick"] = truncate_utf8(patch["tiktok_nick"].get<std::string>(), 120);
    }
    if (patch.contains("avatar")) {
        if (!patch["avatar"].is_string()) {
            if (error) *error = "avatar должен быть строкой";
            return false;
        }
        const std::string avatar = patch["avatar"].get<std::string>();
        if (!avatar.empty()) data_["avatar"] = avatar;
    }
    if (!save_locked()) {
        if (error) *error = "не удалось сохранить профиль";
        return false;
    }
    return true;
}

nlohmann::json Profile::to_json() const {
    std::lock_guard<std::mutex> lock(mutex_);
    nlohmann::json copy = data_;
    copy["avatar_url"] = "/api/profile/avatar";
    return copy;
}

std::filesystem::path Profile::avatar_path() const {
    if (data_.contains("avatar") && data_["avatar"].is_string()) {
        const std::string value = data_["avatar"].get<std::string>();
        if (!value.empty()) {
            auto path = path_from_utf8(value);
            if (!path.is_absolute()) path = output_dir_ / path;
            return path;
        }
    }
    return avatar_path_;
}

std::filesystem::path Profile::ensure_avatar_locked() {
    const auto target = avatar_path();
    std::error_code ec;
    if (std::filesystem::is_regular_file(target, ec) && file_size_safe(target) > 0) {
        return target;
    }
    if (!ensure_directory(target.parent_path(), nullptr)) return {};

    cv::Mat avatar(512, 512, CV_8UC3);
    for (int y = 0; y < avatar.rows; ++y) {
        const double t = static_cast<double>(y) / avatar.rows;
        const cv::Scalar color(
            190 - 100 * t, 45 + 100 * t, 70 + 150 * t);
        avatar.row(y).setTo(color);
    }
    cv::circle(avatar, {420, 80}, 160, cv::Scalar(230, 220, 40), -1, cv::LINE_AA);
    cv::circle(avatar, {60, 470}, 190, cv::Scalar(190, 35, 170), -1, cv::LINE_AA);
    cv::circle(avatar, {256, 256}, 190, cv::Scalar(20, 18, 28), -1, cv::LINE_AA);

    std::string nick = data_.value("tiktok_nick", "@streamer");
    if (!nick.empty() && nick.front() == '@') nick.erase(nick.begin());
    const std::string initial = first_utf8_character(nick.empty() ? "T" : nick);
    const auto font_path = find_font_file(font_candidates_);
    FreeTypeFont font;
    if (!font_path.empty() && font.load(font_path, 220)) {
        font.draw_block(avatar, initial, 256, 145, 380, cv::Scalar(255, 255, 255), 5, 4, 0.7);
    } else {
        cv::putText(avatar, initial, {170, 330}, cv::FONT_HERSHEY_DUPLEX, 4.0,
                    cv::Scalar(255, 255, 255), 8, cv::LINE_AA);
    }
    if (!cv::imwrite(path_to_utf8(target), avatar)) {
        LOG_WARN("Не удалось сохранить аватар: ", path_to_utf8(target));
        return {};
    }
    data_["avatar"] = path_to_utf8(target);
    save_locked();
    return target;
}

std::filesystem::path Profile::get_avatar_placeholder() {
    std::lock_guard<std::mutex> lock(mutex_);
    return ensure_avatar_locked();
}

} // namespace tiktokcliper
