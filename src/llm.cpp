#include "llm.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdio>
#include <mutex>
#include <sstream>

#include <curl/curl.h>
#include <nlohmann/json.hpp>

#include "logger.h"
#include "sha256.h"
#include "util.h"

namespace tiktokcliper {
namespace {

constexpr const char* kPromptVersion = "tiktok-score-v1";
constexpr std::size_t kMaxHttpResponse = 4 * 1024 * 1024;

std::once_flag g_curl_init;

void ensure_curl_initialized() {
    std::call_once(g_curl_init, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

std::size_t curl_write_callback(char* data, std::size_t size, std::size_t count,
                                void* userdata) {
    auto* output = static_cast<std::string*>(userdata);
    const std::size_t bytes = size * count;
    if (output->size() + bytes > kMaxHttpResponse) {
        return 0;
    }
    output->append(data, bytes);
    return bytes;
}

std::string trim_url(std::string value) {
    while (!value.empty() && value.back() == '/') value.pop_back();
    return value;
}

std::string provider_url(const LlmConfig& config) {
    std::string base = trim_url(config.base_url);
    if (config.provider == "ollama") {
        if (ends_with(base, "/api/chat")) return base;
        if (ends_with(base, "/api")) return base + "/chat";
        return base + "/api/chat";
    }
    if (ends_with(base, "/chat/completions")) return base;
    if (ends_with(base, "/v1")) return base + "/chat/completions";
    return base + "/chat/completions";
}

std::string extract_json_object(std::string text) {
    text = trim(text);
    if (starts_with(text, "```")) {
        const auto first_newline = text.find('\n');
        if (first_newline != std::string::npos) {
            text = text.substr(first_newline + 1);
        }
        if (ends_with(trim(text), "```")) {
            text = trim(text);
            text.resize(text.size() - 3);
        }
    }
    const auto first = text.find('{');
    const auto last = text.rfind('}');
    if (first == std::string::npos || last == std::string::npos || last <= first) {
        return {};
    }
    return text.substr(first, last - first + 1);
}

std::string format_window_time(double seconds) {
    return format_duration(seconds);
}

std::string make_user_prompt(const std::vector<LlmWindowInput>& windows,
                             const LlmConfig& config) {
    std::ostringstream prompt;
    prompt <<
        "Ты — продюсер вирусных TikTok/Reels-клипов из Twitch/YouTube-стримов.\n"
        "Оцени каждый фрагмент от 0 до 10 по тому, насколько он интересен для короткого клипа.\n"
        "Учитывай: игровые хайлайты (убийства, взрывы, клатчи, победы), яркие эмоции "
        "(крик, смех, удивление), смешное общение с чатом, высокую энергию голоса, "
        "неожиданные реакции и залипательные моменты. Скучный геймплей без событий — низкий балл.\n"
        "Ответь СТРОГО одним JSON-объектом без markdown и комментариев:\n"
        "{\"results\":[{\"index\":0,\"score\":8.5,\"reason\":\"кратко по-русски\","
        "\"hook\":\"короткий цепляющий заголовок до 60 символов\"}]}\n"
        "index должен совпадать с номером фрагмента. reason — 3-12 слов. hook — без кавычек "
        "и переводов строк. Если речи нет, оцени визуальную/эмоциональную динамику.\n\n";
    for (const auto& window : windows) {
        std::string text = window.text;
        if (static_cast<int>(text.size()) > config.max_input_chars) {
            text = truncate_utf8(text, static_cast<std::size_t>(config.max_input_chars));
        }
        prompt << "Фрагмент " << window.index << " [" << format_window_time(window.start)
               << " — " << format_window_time(window.end) << "]\n";
        prompt << (text.empty() ? "(речь не распознана)" : text) << "\n\n";
    }
    return prompt.str();
}

} // namespace

LlmClient::LlmClient(const AppConfig& config) : config_(config) {
    ensure_curl_initialized();
}

std::string LlmClient::cache_key_for(const LlmWindowInput& input) const {
    std::ostringstream key;
    key << kPromptVersion << '|' << config_.llm.provider << '|' << config_.llm.model << '|'
        << input.text;
    return sha256_hex(key.str());
}

LlmWindowScore LlmClient::load_cached(const LlmWindowInput& input) const {
    LlmWindowScore score;
    score.index = input.index;
    const auto path = config_.paths.cache / "llm" / (cache_key_for(input) + ".json");
    nlohmann::json root;
    if (!read_json_file(path, root, nullptr) || !root.is_object()) return score;
    if (root.value("prompt_version", "") != kPromptVersion) return score;
    score.score = root.value("score", 0.0);
    score.reason = root.value("reason", "");
    score.hook = root.value("hook", "");
    score.ok = score.score > 0.0;
    return score;
}

void LlmClient::save_cached(const LlmWindowScore& score, const LlmWindowInput& input) const {
    const auto path = config_.paths.cache / "llm" / (cache_key_for(input) + ".json");
    nlohmann::json root = {
        {"prompt_version", kPromptVersion},
        {"score", score.score},
        {"reason", score.reason},
        {"hook", score.hook},
        {"model", config_.llm.model}};
    std::string error;
    if (!write_json_file(path, root, &error)) {
        LOG_WARN("Не удалось сохранить LLM-кэш: ", error);
    }
}

bool LlmClient::request(const std::string& user_prompt, std::string& content,
                        std::string& error) {
    if (config_.llm.provider == "openai" && config_.llm.api_key.empty()) {
        error = "для OpenAI API не задан llm.api_key (или OPENAI_API_KEY)";
        return false;
    }

    nlohmann::json body;
    const std::string system_prompt =
        "Ты строгий редактор коротких видео. Возвращай только валидный JSON.";
    if (config_.llm.provider == "ollama") {
        body = {
            {"model", config_.llm.model},
            {"messages", nlohmann::json::array({
                {{"role", "system"}, {"content", system_prompt}},
                {{"role", "user"}, {"content", user_prompt}}})},
            {"stream", false},
            {"format", "json"},
            {"options", {{"temperature", config_.llm.temperature}, {"num_predict", 1200}}}};
    } else {
        body = {
            {"model", config_.llm.model},
            {"messages", nlohmann::json::array({
                {{"role", "system"}, {"content", system_prompt}},
                {{"role", "user"}, {"content", user_prompt}}})},
            {"temperature", config_.llm.temperature},
            {"response_format", {{"type", "json_object"}}}};
    }
    const std::string payload = body.dump();
    const std::string url = provider_url(config_.llm);

    CURL* curl = curl_easy_init();
    if (!curl) {
        error = "не удалось инициализировать libcurl";
        return false;
    }
    struct CurlGuard {
        CURL* curl;
        ~CurlGuard() { curl_easy_cleanup(curl); }
    } guard{curl};

    std::string response;
    char error_buffer[CURL_ERROR_SIZE]{};
    curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Content-Type: application/json");
    headers = curl_slist_append(headers, "Accept: application/json");
    if (!config_.llm.api_key.empty()) {
        const std::string auth = "Authorization: Bearer " + config_.llm.api_key;
        headers = curl_slist_append(headers, auth.c_str());
    }
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, payload.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(payload.size()));
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_callback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, static_cast<long>(config_.llm.timeout_sec));
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT,
                     static_cast<long>(config_.llm.connect_timeout_sec));
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "TiktokCliper/0.1");
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, error_buffer);

    const CURLcode rc = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_slist_free_all(headers);

    if (rc != CURLE_OK) {
        error = "LLM HTTP ошибка: " +
            std::string(error_buffer[0] ? error_buffer : curl_easy_strerror(rc));
        return false;
    }
    if (status < 200 || status >= 300) {
        error = "LLM вернул HTTP " + std::to_string(status) + ": " +
                truncate_utf8(response, 500);
        return false;
    }

    nlohmann::json parsed;
    try {
        parsed = nlohmann::json::parse(response);
    } catch (const std::exception& ex) {
        error = "некорректный JSON от LLM: " + std::string(ex.what());
        return false;
    }

    try {
        if (config_.llm.provider == "ollama") {
            if (parsed.contains("message") && parsed["message"].is_object()) {
                content = parsed["message"].value("content", "");
            } else if (parsed.contains("response")) {
                content = parsed.value("response", "");
            }
        } else {
            if (parsed.contains("choices") && parsed["choices"].is_array() &&
                !parsed["choices"].empty()) {
                const auto& choice = parsed["choices"][0];
                if (choice.contains("message") && choice["message"].is_object()) {
                    content = choice["message"].value("content", "");
                }
            }
        }
    } catch (...) {
        error = "не удалось прочитать ответ LLM";
        return false;
    }
    if (content.empty()) {
        error = "LLM вернул пустой ответ";
        return false;
    }
    return true;
}

std::vector<LlmWindowScore> LlmClient::score_batch(
    const std::vector<LlmWindowInput>& windows, std::string* error) {
    std::vector<LlmWindowScore> results(windows.size());
    std::vector<LlmWindowInput> missing;
    std::vector<std::size_t> missing_positions;
    for (std::size_t i = 0; i < windows.size(); ++i) {
        results[i].index = windows[i].index;
        auto cached = load_cached(windows[i]);
        if (cached.ok) {
            results[i] = std::move(cached);
        } else {
            missing.push_back(windows[i]);
            missing_positions.push_back(i);
        }
    }
    if (missing.empty()) return results;
    if (disabled_ || !config_.llm.enabled) {
        if (error) *error = "LLM отключён";
        return results;
    }

    const std::string prompt = make_user_prompt(missing, config_.llm);
    std::string content;
    std::string http_error;
    LOG_INFO("LLM: запрос ", missing.size(), " окон (", config_.llm.provider, "/",
             config_.llm.model, ")");
    if (!request(prompt, content, http_error)) {
        ++consecutive_failures_;
        if (consecutive_failures_ >= 2) disabled_ = true;
        if (error) *error = http_error;
        LOG_WARN("LLM недоступен: ", http_error);
        return results;
    }

    nlohmann::json parsed;
    try {
        parsed = nlohmann::json::parse(extract_json_object(content));
    } catch (const std::exception& ex) {
        ++consecutive_failures_;
        if (consecutive_failures_ >= 2) disabled_ = true;
        if (error) *error = "LLM вернул не-JSON: " + std::string(ex.what());
        return results;
    }

    nlohmann::json entries;
    if (parsed.is_array()) {
        entries = parsed;
    } else if (parsed.contains("results") && parsed["results"].is_array()) {
        entries = parsed["results"];
    } else if (parsed.contains("score")) {
        entries = nlohmann::json::array({parsed});
    }
    if (!entries.is_array()) {
        if (error) *error = "в ответе LLM нет массива results";
        ++consecutive_failures_;
        return results;
    }

    consecutive_failures_ = 0;
    std::size_t fallback_index = 0;
    for (const auto& entry : entries) {
        if (!entry.is_object()) continue;
        const int response_index = entry.value("index", static_cast<int>(fallback_index));
        ++fallback_index;
        auto it = std::find_if(missing.begin(), missing.end(),
            [&](const LlmWindowInput& input) { return input.index == response_index; });
        if (it == missing.end()) {
            if (missing_positions.size() > fallback_index - 1) {
                it = missing.begin() + static_cast<std::ptrdiff_t>(fallback_index - 1);
            } else {
                continue;
            }
        }
        const std::size_t missing_pos = static_cast<std::size_t>(it - missing.begin());
        if (missing_pos >= missing_positions.size()) continue;
        LlmWindowScore score;
        score.index = response_index;
        score.score = std::clamp(entry.value("score", 0.0), 0.0, 10.0);
        score.reason = truncate_utf8(entry.value("reason", ""), 300);
        score.hook = truncate_utf8(entry.value("hook", ""), 120);
        score.ok = true;
        results[missing_positions[missing_pos]] = score;
        save_cached(score, missing[missing_pos]);
    }
    return results;
}

} // namespace tiktokcliper
