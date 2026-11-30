#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
// WIN32_LEAN_AND_MEAN and NOMINMAX come from the target compile definitions.
#include <windows.h>
#include <shellapi.h>
#else
#include <csignal>
#include <unistd.h>
#endif

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

#include "clip_store.h"
#include "config.h"
#include "logger.h"
#include "process_runner.h"
#include "profile.h"
#include "task_manager.h"
#include "util.h"
#include "version.h"
#include "web_server.h"

namespace tiktokcliper {
namespace {

std::atomic<bool> g_stop{false};

#ifdef _WIN32
BOOL WINAPI console_ctrl_handler(DWORD type) {
    switch (type) {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
        case CTRL_CLOSE_EVENT:
        case CTRL_SHUTDOWN_EVENT:
            g_stop.store(true);
            return TRUE;
        default:
            return FALSE;
    }
}
#else
void signal_handler(int) {
    g_stop.store(true);
}
#endif

struct Options {
    std::string config_path;
    std::string host;
    int port = -1;
    int browser = -1; // -1 = config, 0 = off, 1 = on
    bool check = false;
    bool help = false;
    bool version = false;
    std::string log_level;
};

std::filesystem::path executable_dir(const char* argv0) {
#ifdef _WIN32
    std::wstring buffer(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(),
                                            static_cast<DWORD>(buffer.size()));
    if (length > 0) {
        buffer.resize(length);
        return std::filesystem::path(buffer).parent_path();
    }
#elif defined(__linux__)
    std::error_code ec;
    const auto path = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (!ec) return path.parent_path();
#elif defined(__APPLE__)
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::string buffer(size, '\0');
    if (_NSGetExecutablePath(buffer.data(), &size) == 0) {
        return std::filesystem::absolute(buffer).parent_path();
    }
#endif
    std::error_code ec;
    const auto path = std::filesystem::absolute(argv0 ? argv0 : ".", ec);
    return ec ? std::filesystem::current_path() : path.parent_path();
}

std::filesystem::path find_config_file(const std::filesystem::path& exe_dir,
                                       const std::string& explicit_path) {
    if (!explicit_path.empty()) return absolute_normal(path_from_utf8(explicit_path));
    std::error_code ec;
    const std::vector<std::filesystem::path> candidates = {
        exe_dir / "config.json",
        std::filesystem::current_path(ec) / "config.json",
        exe_dir / ".." / "config.json"};
    for (const auto& candidate : candidates) {
        if (std::filesystem::is_regular_file(candidate, ec)) {
            return absolute_normal(candidate);
        }
        ec.clear();
    }
    return exe_dir / "config.json";
}

bool parse_int(const std::string& value, int& out) {
    try {
        std::size_t used = 0;
        const int parsed = std::stoi(value, &used);
        if (used != value.size()) return false;
        out = parsed;
        return true;
    } catch (...) {
        return false;
    }
}

bool parse_options(int argc, char** argv, Options& options, std::string& error) {
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto next = [&](std::string& value) {
            if (i + 1 >= argc) {
                error = "для " + arg + " нужно значение";
                return false;
            }
            value = argv[++i];
            return true;
        };
        if (arg == "--help" || arg == "-h") {
            options.help = true;
        } else if (arg == "--version") {
            options.version = true;
        } else if (arg == "--check") {
            options.check = true;
        } else if (arg == "--open-browser") {
            options.browser = 1;
        } else if (arg == "--no-browser") {
            options.browser = 0;
        } else if (arg == "--config") {
            if (!next(options.config_path)) return false;
        } else if (arg == "--host") {
            if (!next(options.host)) return false;
        } else if (arg == "--port") {
            std::string value;
            if (!next(value)) return false;
            if (!parse_int(value, options.port)) {
                error = "некорректный --port";
                return false;
            }
        } else if (arg == "--log-level") {
            if (!next(options.log_level)) return false;
        } else {
            error = "неизвестный аргумент: " + arg;
            return false;
        }
    }
    return true;
}

void print_help() {
    std::cout <<
        "TiktokCliper " TIKTOKCLIPER_VERSION "\n"
        "\n"
        "Использование: TiktokCliper [опции]\n"
        "\n"
        "Опции:\n"
        "  --config <path>    путь к config.json\n"
        "  --host <addr>      адрес HTTP-сервера (по умолчанию из конфига)\n"
        "  --port <port>      порт HTTP-сервера\n"
        "  --open-browser     открыть веб-интерфейс после запуска\n"
        "  --no-browser       не открывать браузер\n"
        "  --check            проверить зависимости и выйти\n"
        "  --log-level <lvl>  trace|debug|info|warn|error\n"
        "  --version          показать версию\n"
        "  -h, --help         эта справка\n";
}

LogLevel parse_log_level(const std::string& value, LogLevel fallback) {
    const std::string level = to_lower(value);
    if (level == "trace") return LogLevel::Trace;
    if (level == "debug") return LogLevel::Debug;
    if (level == "info") return LogLevel::Info;
    if (level == "warn" || level == "warning") return LogLevel::Warn;
    if (level == "error") return LogLevel::Error;
    return fallback;
}

void open_browser(const std::string& url) {
#ifdef _WIN32
    const std::wstring wide = path_from_utf8(url).wstring();
    ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#elif defined(__APPLE__)
    const std::string command = "open \"" + url + "\" >/dev/null 2>&1 &";
    std::system(command.c_str());
#else
    const std::string command = "xdg-open \"" + url + "\" >/dev/null 2>&1 &";
    std::system(command.c_str());
#endif
}

int run_check(const AppConfig& config) {
    auto line = [](const std::string& name, bool ok, const std::string& detail) {
        std::cout << (ok ? "[OK]   " : "[MISS] ") << name;
        if (!detail.empty()) std::cout << " — " << detail;
        std::cout << '\n';
    };
    std::cout << "TiktokCliper " TIKTOKCLIPER_VERSION "\n";
    std::cout << "Конфиг: " << path_to_utf8(config.config_file) << "\n\n";

    const auto yt_dlp = find_executable(config.binaries.yt_dlp);
    line("yt-dlp", yt_dlp.has_value(), yt_dlp ? path_to_utf8(*yt_dlp) : config.binaries.yt_dlp);
    const auto ffmpeg = find_executable(config.binaries.ffmpeg);
    line("ffmpeg", ffmpeg.has_value(), ffmpeg ? path_to_utf8(*ffmpeg) : config.binaries.ffmpeg);
    const auto ffprobe = find_executable(config.binaries.ffprobe);
    line("ffprobe", ffprobe.has_value(), ffprobe ? path_to_utf8(*ffprobe) : config.binaries.ffprobe);

    const bool whisper_model = std::filesystem::is_regular_file(config.whisper.model);
    line("whisper model", !config.whisper.enabled || whisper_model,
         path_to_utf8(config.whisper.model) +
         (whisper_model ? " (" + human_bytes(file_size_safe(config.whisper.model)) + ")" : ""));

    std::string output_error;
    const bool output_ok = ensure_directory(config.paths.output, &output_error);
    line("output", output_ok, output_ok ? path_to_utf8(config.paths.output) : output_error);

    const bool real_esrgan = command_exists(config.binaries.real_esrgan);
    line("Real-ESRGAN (опционально)", real_esrgan,
         real_esrgan ? config.binaries.real_esrgan : "не найден — будет фильтр FFmpeg");

    std::cout << "\nLLM: " << (config.llm.enabled ? "включён" : "выключен")
              << " (" << config.llm.provider << "/" << config.llm.model << ")\n";
    std::cout << "Whisper: " << (config.whisper.enabled ? "включён" : "выключен")
              << " (" << config.whisper.language << ")\n";
#ifdef TIKTOKCLIPER_NO_WHISPER
    std::cout << "Сборка: без whisper.cpp (TIKTOKCLIPER_WITH_WHISPER=OFF)\n";
#else
    std::cout << "Сборка: с whisper.cpp\n";
#endif

    const bool required = yt_dlp.has_value() && ffmpeg.has_value() && output_ok;
    return required ? 0 : 1;
}

} // namespace
} // namespace tiktokcliper

int main(int argc, char** argv) {
    using namespace tiktokcliper;

    Options options;
    std::string error;
    if (!parse_options(argc, argv, options, error)) {
        std::cerr << error << "\n\n";
        print_help();
        return 2;
    }
    if (options.help) {
        print_help();
        return 0;
    }
    if (options.version) {
        std::cout << "TiktokCliper " TIKTOKCLIPER_VERSION "\n";
        return 0;
    }

    const auto exe_dir = executable_dir(argc > 0 ? argv[0] : nullptr);
    const auto config_path = find_config_file(exe_dir, options.config_path);
    std::string config_error;
    auto loaded = AppConfig::load(config_path, &config_error);
    if (!loaded) {
        std::cerr << "Не удалось загрузить конфиг " << path_to_utf8(config_path)
                  << ":\n  " << config_error << "\n";
        return 1;
    }
    AppConfig config = std::move(*loaded);
    if (options.port > 0) config.server.port = options.port;
    if (!options.host.empty()) config.server.host = options.host;
    if (options.browser >= 0) config.server.open_browser = options.browser == 1;
    if (!config.validate(&config_error)) {
        std::cerr << "Некорректный конфиг: " << config_error << "\n";
        return 1;
    }

    Logger::instance().init(config.paths.log_file,
                            parse_log_level(options.log_level, LogLevel::Info));

    std::cout << "\n  TiktokCliper " TIKTOKCLIPER_VERSION "\n"
              << "  Конфиг: " << path_to_utf8(config.config_file) << "\n"
              << "  Выход:  " << path_to_utf8(config.paths.output) << "\n\n";

    const std::vector<std::filesystem::path> directories = {
        config.paths.output,
        config.paths.work,
        config.paths.cache,
        config.paths.models,
        config.paths.assets,
        config.paths.cover_templates,
        config.paths.fonts,
        config.paths.log_file.parent_path()};
    for (const auto& directory : directories) {
        std::string directory_error;
        if (!ensure_directory(directory, &directory_error)) {
            LOG_ERROR(directory_error);
            return 1;
        }
    }

    if (options.check) {
        return run_check(config);
    }

    if (!command_exists(config.binaries.yt_dlp)) {
        LOG_WARN("yt-dlp не найден в PATH — скачивание не будет работать. "
                 "Установите yt-dlp или задайте binaries.yt_dlp.");
    }
    if (!command_exists(config.binaries.ffmpeg)) {
        LOG_WARN("ffmpeg не найден в PATH — нарезка и сборка не будут работать. "
                 "Установите FFmpeg или задайте binaries.ffmpeg.");
    }
    if (config.whisper.enabled && !std::filesystem::is_regular_file(config.whisper.model)) {
        LOG_WARN("Модель Whisper не найдена: ", path_to_utf8(config.whisper.model),
                 ". Запустите scripts/fetch_model.ps1 (или fetch_model.sh). "
                 "Без модели клипы будут без субтитров и LLM-оценки.");
    }
    if (config.llm.enabled) {
        LOG_INFO("LLM: ", config.llm.provider, " / ", config.llm.model, " @ ",
                 config.llm.base_url);
    }

    Profile profile(config.paths.profile_file, config.profile, config.paths.output,
                    {config.paths.fonts / "Montserrat-Bold.ttf",
                     config.cover.font_file,
                     config.subtitles.font_file});
    profile.load();

    ClipStore store(config.paths.clips_file, config.paths.output);
    store.load();

    TaskManager tasks(config, store, profile);
    WebServer server(config, tasks, store, profile);
    if (!server.start(&error)) {
        LOG_ERROR(error);
        return 1;
    }

    if (config.server.open_browser) {
        open_browser(server.url());
    }

    std::cout << "  Веб-интерфейс: " << server.url() << "\n"
              << "  Ctrl+C — выход.\n\n";

#ifdef _WIN32
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
#else
    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);
#endif

    while (!g_stop.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }

    LOG_INFO("Завершение приложения...");
    server.stop();
    tasks.shutdown();
    profile.save();
    Logger::instance().shutdown();
    return 0;
}
