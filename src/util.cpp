#include "util.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <random>
#include <sstream>
#include <system_error>

namespace tiktokcliper {

std::string trim(std::string_view value) {
    std::size_t begin = 0;
    while (begin < value.size() && std::isspace(static_cast<unsigned char>(value[begin]))) {
        ++begin;
    }
    std::size_t end = value.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(value[end - 1]))) {
        --end;
    }
    return std::string(value.substr(begin, end - begin));
}

std::string to_lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

std::string to_upper(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::toupper(c));
    });
    return value;
}

bool starts_with(std::string_view value, std::string_view prefix) {
    return value.size() >= prefix.size() && value.substr(0, prefix.size()) == prefix;
}

bool ends_with(std::string_view value, std::string_view suffix) {
    return value.size() >= suffix.size() &&
           value.substr(value.size() - suffix.size()) == suffix;
}

bool contains_case_insensitive(std::string_view haystack, std::string_view needle) {
    if (needle.empty()) {
        return true;
    }
    const std::string lower_haystack = to_lower(std::string(haystack));
    const std::string lower_needle = to_lower(std::string(needle));
    return lower_haystack.find(lower_needle) != std::string::npos;
}

std::vector<std::string> split(std::string_view value, char delimiter) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= value.size()) {
        const std::size_t end = value.find(delimiter, start);
        if (end == std::string_view::npos) {
            parts.emplace_back(value.substr(start));
            break;
        }
        parts.emplace_back(value.substr(start, end - start));
        start = end + 1;
    }
    return parts;
}

std::string join(const std::vector<std::string>& values, std::string_view delimiter) {
    std::string out;
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i > 0) {
            out.append(delimiter);
        }
        out.append(values[i]);
    }
    return out;
}

std::string replace_all(std::string value, std::string_view from, std::string_view to) {
    if (from.empty()) {
        return value;
    }
    std::size_t position = 0;
    while ((position = value.find(from, position)) != std::string::npos) {
        value.replace(position, from.size(), to);
        position += to.size();
    }
    return value;
}

std::string truncate_utf8(std::string_view value, std::size_t max_bytes) {
    if (value.size() <= max_bytes) {
        return std::string(value);
    }
    std::size_t end = max_bytes;
    // Do not cut a multi-byte UTF-8 sequence in half.
    while (end > 0 && (static_cast<unsigned char>(value[end]) & 0xC0u) == 0x80u) {
        --end;
    }
    return std::string(value.substr(0, end));
}

std::string sanitize_filename(std::string_view value, std::size_t max_bytes) {
    std::string out;
    out.reserve(std::min(value.size(), max_bytes));
    for (unsigned char c : value) {
        if (out.size() >= max_bytes) {
            break;
        }
        if (c < 32 || c == 127) {
            continue;
        }
        switch (c) {
            case '<': case '>': case ':': case '"': case '/': case '\\':
            case '|': case '?': case '*': case '\n': case '\r': case '\t':
                out.push_back('_');
                break;
            default:
                out.push_back(static_cast<char>(c));
                break;
        }
    }
    out = trim(out);
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) {
        out.pop_back();
    }
    if (out.empty()) {
        out = "untitled";
    }
    return out;
}

std::string html_escape(std::string_view value) {
    std::string out;
    out.reserve(value.size());
    for (char c : value) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&#39;"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

std::string format_double(double value, int precision) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(precision) << value;
    return out.str();
}

std::string format_duration(double seconds) {
    if (seconds < 0.0) {
        seconds = 0.0;
    }
    const auto total = static_cast<std::int64_t>(seconds + 0.5);
    const std::int64_t hours = total / 3600;
    const std::int64_t minutes = (total % 3600) / 60;
    const std::int64_t secs = total % 60;
    std::ostringstream out;
    out << std::setfill('0') << std::setw(2) << hours << ':'
        << std::setw(2) << minutes << ':' << std::setw(2) << secs;
    return out.str();
}

std::string format_timestamp_filename() {
    const auto now = std::chrono::system_clock::now();
    const auto time = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &time);
#else
    localtime_r(&time, &tm);
#endif
    std::ostringstream out;
    out << std::put_time(&tm, "%Y%m%d_%H%M%S");
    return out.str();
}

std::string iso8601_utc_now() {
    const auto now = std::chrono::system_clock::now();
    const auto time = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &time);
#else
    gmtime_r(&time, &tm);
#endif
    std::ostringstream out;
    out << std::put_time(&tm, "%Y-%m-%dT%H:%M:%SZ");
    return out.str();
}

std::string make_id(std::size_t bytes) {
    static thread_local std::mt19937_64 rng(std::random_device{}() ^
        static_cast<std::uint64_t>(std::chrono::high_resolution_clock::now().time_since_epoch().count()));
    std::uniform_int_distribution<int> dist(0, 255);
    std::ostringstream out;
    out << std::hex << std::setfill('0');
    for (std::size_t i = 0; i < bytes; ++i) {
        out << std::setw(2) << dist(rng);
    }
    return out.str();
}

std::string get_env_string(std::string_view name) {
    const std::string key(name);
#ifdef _WIN32
    char* buffer = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&buffer, &length, key.c_str()) == 0 && buffer != nullptr) {
        std::string value(buffer);
        std::free(buffer);
        return value;
    }
    return {};
#else
    const char* value = std::getenv(key.c_str());
    return value ? std::string(value) : std::string{};
#endif
}

std::filesystem::path path_from_utf8(std::string_view value) {
#ifdef _WIN32
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(value.data()), value.size()));
#else
    return std::filesystem::path(std::string(value));
#endif
}

std::string path_to_utf8(const std::filesystem::path& path) {
#ifdef _WIN32
    const auto text = path.u8string();
    return std::string(text.begin(), text.end());
#else
    return path.string();
#endif
}

std::filesystem::path absolute_normal(const std::filesystem::path& path) {
    std::error_code ec;
    auto absolute = std::filesystem::absolute(path, ec);
    if (ec) {
        absolute = path;
    }
    return absolute.lexically_normal();
}

bool is_subpath(const std::filesystem::path& child, const std::filesystem::path& parent) {
    const auto c = absolute_normal(child);
    const auto p = absolute_normal(parent);
    auto rel = c.lexically_relative(p);
    if (rel.empty()) {
        return c == p;
    }
    return *rel.begin() != std::filesystem::path("..");
}

bool ensure_directory(const std::filesystem::path& path, std::string* error) {
    if (path.empty()) {
        return true;
    }
    std::error_code ec;
    if (std::filesystem::exists(path, ec)) {
        return std::filesystem::is_directory(path, ec);
    }
    std::filesystem::create_directories(path, ec);
    if (ec) {
        if (error) {
            *error = "не удалось создать каталог " + path_to_utf8(path) + ": " + ec.message();
        }
        return false;
    }
    return true;
}

std::optional<std::string> read_text_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return std::nullopt;
    }
    std::ostringstream out;
    out << input.rdbuf();
    return out.str();
}

bool write_text_file(const std::filesystem::path& path, std::string_view content,
                     std::string* error) {
    if (!ensure_directory(path.parent_path(), error)) {
        return false;
    }
    const auto temp = std::filesystem::path(path).concat(".tmp");
    {
        std::ofstream output(temp, std::ios::binary | std::ios::trunc);
        if (!output) {
            if (error) {
                *error = "не удалось открыть файл " + path_to_utf8(path);
            }
            return false;
        }
        output.write(content.data(), static_cast<std::streamsize>(content.size()));
        if (!output) {
            if (error) {
                *error = "ошибка записи " + path_to_utf8(path);
            }
            return false;
        }
    }
    std::error_code ec;
    std::filesystem::rename(temp, path, ec);
    if (ec) {
        std::filesystem::remove(temp, ec);
        if (error) {
            *error = "не удалось заменить " + path_to_utf8(path) + ": " + ec.message();
        }
        return false;
    }
    return true;
}

bool read_json_file(const std::filesystem::path& path, nlohmann::json& out,
                    std::string* error) {
    auto text = read_text_file(path);
    if (!text) {
        if (error) {
            *error = "не удалось прочитать " + path_to_utf8(path);
        }
        return false;
    }
    try {
        out = nlohmann::json::parse(*text);
        return true;
    } catch (const std::exception& ex) {
        if (error) {
            *error = "некорректный JSON в " + path_to_utf8(path) + ": " + ex.what();
        }
        return false;
    }
}

bool write_json_file(const std::filesystem::path& path, const nlohmann::json& value,
                     std::string* error) {
    return write_text_file(path, value.dump(2), error);
}

std::uintmax_t file_size_safe(const std::filesystem::path& path) {
    std::error_code ec;
    return std::filesystem::file_size(path, ec);
}

std::string human_bytes(std::uintmax_t bytes) {
    static const char* units[] = {"Б", "КБ", "МБ", "ГБ", "ТБ"};
    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1024.0 && unit < 4) {
        value /= 1024.0;
        ++unit;
    }
    std::ostringstream out;
    out << std::fixed << std::setprecision(value >= 100.0 || unit == 0 ? 0 : 1)
        << value << ' ' << units[unit];
    return out.str();
}

} // namespace tiktokcliper
