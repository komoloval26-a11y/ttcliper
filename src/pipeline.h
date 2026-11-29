#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "config.h"

namespace tiktokcliper {

class ClipStore;
class Profile;

struct PipelineResult {
    bool ok = false;
    bool cancelled = false;
    std::string error;
    std::vector<std::string> warnings;
    int clips_created = 0;
    nlohmann::json meta;
};

using PipelineProgressFn =
    std::function<void(int percent, const std::string& stage, const std::string& detail)>;

class Pipeline {
public:
    static PipelineResult run(const std::string& url,
                              const AppConfig& config,
                              const std::string& job_id,
                              ClipStore& store,
                              Profile& profile,
                              PipelineProgressFn progress,
                              std::atomic<bool>* cancel);
};

} // namespace tiktokcliper
