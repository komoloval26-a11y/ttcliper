#pragma once

#include <filesystem>
#include <mutex>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

namespace tiktokcliper {

// Thread-safe persistent store for output/clips.json. Records keep only
// relative file names; absolute paths and URLs are produced by the HTTP layer.
class ClipStore {
public:
    ClipStore(std::filesystem::path file, std::filesystem::path output_dir);

    void load();

    // Assigns id/created_at when missing and prepends the record. Returns the
    // stored record (with the generated fields).
    nlohmann::json add(nlohmann::json clip);

    nlohmann::json list() const;
    std::optional<nlohmann::json> get(const std::string& id) const;
    bool remove(const std::string& id, std::string* error = nullptr);

    std::size_t size() const;
    std::filesystem::path output_dir() const { return output_dir_; }
    std::filesystem::path file() const { return file_; }

private:
    bool save_locked();

    mutable std::mutex mutex_;
    std::filesystem::path file_;
    std::filesystem::path output_dir_;
    nlohmann::json clips_ = nlohmann::json::array();
};

} // namespace tiktokcliper
