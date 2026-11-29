#pragma once

#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "config.h"

namespace tiktokcliper {

class Profile {
public:
    Profile(const std::filesystem::path& file,
            const ProfileConfig& defaults,
            const std::filesystem::path& output_dir,
            const std::vector<std::filesystem::path>& font_candidates);

    bool load();
    bool save();
    void add_clip(const nlohmann::json& clip);
    bool remove_clip(const std::string& id);
    bool update(const nlohmann::json& patch, std::string* error = nullptr);
    nlohmann::json to_json() const;

    // Returns the path to a generated 512x512 PNG avatar (or an existing one).
    std::filesystem::path get_avatar_placeholder();

private:
    bool save_locked();
    std::filesystem::path ensure_avatar_locked();
    std::filesystem::path avatar_path() const;

    mutable std::mutex mutex_;
    std::filesystem::path file_;
    std::filesystem::path output_dir_;
    std::filesystem::path avatar_path_;
    std::vector<std::filesystem::path> font_candidates_;
    nlohmann::json data_;
};

} // namespace tiktokcliper
