#pragma once

#include <string>
#include <vector>

#include "config.h"

namespace tiktokcliper {

struct LlmWindowInput {
    int index = 0;
    double start = 0.0;
    double end = 0.0;
    std::string text;
};

struct LlmWindowScore {
    int index = 0;
    double score = 0.0;
    std::string reason;
    std::string hook;
    bool ok = false;
};

class LlmClient {
public:
    explicit LlmClient(const AppConfig& config);

    bool enabled() const { return config_.llm.enabled && !disabled_; }
    bool disabled() const { return disabled_; }

    // Cached window scores are returned immediately. Missing windows are sent
    // in one request (the caller batches them). On a hard failure the client
    // disables itself to avoid waiting for a timeout on every window.
    std::vector<LlmWindowScore> score_batch(const std::vector<LlmWindowInput>& windows,
                                            std::string* error = nullptr);

private:
    LlmWindowScore load_cached(const LlmWindowInput& input) const;
    void save_cached(const LlmWindowScore& score, const LlmWindowInput& input) const;
    std::string cache_key_for(const LlmWindowInput& input) const;
    bool request(const std::string& user_prompt, std::string& content, std::string& error);

    AppConfig config_;
    bool disabled_ = false;
    int consecutive_failures_ = 0;
};

} // namespace tiktokcliper
