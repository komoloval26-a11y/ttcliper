#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace tiktokcliper {

std::string trim(std::string_view value);
std::string to_lower(std::string value);
std::string to_upper(std::string value);
bool starts_with(std::string_view value, std::string_view prefix);
bool ends_with(std::string_view value, std::string_view suffix);
bool contains_case_insensitive(std::string_view haystack, std::string_view needle);
std::vector<std::string> split(std::string_view value, char delimiter);
std::string join(const std::vector<std::string>& values, std::string_view delimiter);
std::string replace_all(std::string value, std::string_view from, std::string_view to);
std::string truncate_utf8(std::string_view value, std::size_t max_bytes);
std::string sanitize_filename(std::string_view value, std::size_t max_bytes = 120);
std::string html_escape(std::string_view value);

std::string format_double(double value, int precision = 1);
std::string format_duration(double seconds);
std::string format_timestamp_filename();
std::string iso8601_utc_now();
std::string make_id(std::size_t bytes = 8);
std::string get_env_string(std::string_view name);

std::filesystem::path path_from_utf8(std::string_view value);
std::string path_to_utf8(const std::filesystem::path& path);
std::filesystem::path absolute_normal(const std::filesystem::path& path);
bool is_subpath(const std::filesystem::path& child, const std::filesystem::path& parent);
bool ensure_directory(const std::filesystem::path& path, std::string* error = nullptr);

std::optional<std::string> read_text_file(const std::filesystem::path& path);
bool write_text_file(const std::filesystem::path& path, std::string_view content,
                     std::string* error = nullptr);
bool read_json_file(const std::filesystem::path& path, nlohmann::json& out,
                    std::string* error = nullptr);
bool write_json_file(const std::filesystem::path& path, const nlohmann::json& value,
                     std::string* error = nullptr);

std::uintmax_t file_size_safe(const std::filesystem::path& path);
std::string human_bytes(std::uintmax_t bytes);

template <typename T>
T json_or(const nlohmann::json& object, const char* key, T fallback) {
    if (!object.is_object()) {
        return fallback;
    }
    auto it = object.find(key);
    if (it == object.end() || it->is_null()) {
        return fallback;
    }
    try {
        return it->get<T>();
    } catch (...) {
        return fallback;
    }
}

} // namespace tiktokcliper
