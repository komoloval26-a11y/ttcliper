#include "process_runner.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <sstream>
#include <thread>

#include "logger.h"
#include "util.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace tiktokcliper {
namespace {

constexpr std::size_t kMaxCapturedOutput = 8 * 1024 * 1024;

void append_limited(std::string& target, std::string_view text) {
    if (target.size() >= kMaxCapturedOutput) {
        return;
    }
    const std::size_t available = kMaxCapturedOutput - target.size();
    target.append(text.substr(0, std::min(available, text.size())));
}

class LineSplitter {
public:
    using Callback = std::function<void(std::string_view)>;
    LineSplitter(std::string& capture, Callback callback)
        : capture_(capture), callback_(std::move(callback)) {}

    void feed(std::string_view bytes) {
        append_limited(capture_, bytes);
        for (char c : bytes) {
            if (c == '\n') {
                if (!line_.empty() && line_.back() == '\r') {
                    line_.pop_back();
                }
                emit();
            } else {
                line_.push_back(c);
                if (line_.size() > 64 * 1024) {
                    emit();
                }
            }
        }
    }

    void finish() {
        if (!line_.empty()) {
            if (line_.back() == '\r') line_.pop_back();
            emit();
        }
    }

private:
    void emit() {
        if (callback_) {
            try {
                callback_(line_);
            } catch (...) {
                // A progress callback must never crash a child process runner.
            }
        }
        line_.clear();
    }

    std::string& capture_;
    Callback callback_;
    std::string line_;
};

std::string tail_impl(const std::string& value, std::size_t max_chars) {
    if (value.size() <= max_chars) return value;
    return value.substr(value.size() - max_chars);
}

#ifdef _WIN32

std::wstring utf8_to_wide(std::string_view text) {
    if (text.empty()) return {};
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                           static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) {
        const int fallback = MultiByteToWideChar(CP_ACP, 0, text.data(),
                                                  static_cast<int>(text.size()), nullptr, 0);
        if (fallback <= 0) return {};
        std::wstring result(static_cast<std::size_t>(fallback), L'\0');
        MultiByteToWideChar(CP_ACP, 0, text.data(), static_cast<int>(text.size()),
                            result.data(), fallback);
        return result;
    }
    std::wstring result(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                        static_cast<int>(text.size()), result.data(), length);
    return result;
}

std::string wide_to_utf8(std::wstring_view text) {
    if (text.empty()) return {};
    const int length = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                           nullptr, 0, nullptr, nullptr);
    if (length <= 0) return {};
    std::string result(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                        result.data(), length, nullptr, nullptr);
    return result;
}

std::wstring get_last_error_text(DWORD code) {
    wchar_t* buffer = nullptr;
    const DWORD size = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
            FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
    std::wstring result;
    if (size > 0 && buffer) {
        result.assign(buffer, size);
        while (!result.empty() && (result.back() == L'\r' || result.back() == L'\n' ||
                                   result.back() == L' ' || result.back() == L'.')) {
            result.pop_back();
        }
    }
    if (buffer) LocalFree(buffer);
    if (result.empty()) result = L"Windows error " + std::to_wstring(code);
    return result;
}

std::string quote_windows_arg_impl(const std::string& arg) {
    const std::wstring wide = utf8_to_wide(arg);
    if (wide.empty()) return "\"\"";
    const bool needs_quotes = wide.find_first_of(L" \t\n\v\"") != std::wstring::npos;
    if (!needs_quotes) return arg;

    std::wstring quoted = L"\"";
    std::size_t backslashes = 0;
    for (wchar_t c : wide) {
        if (c == L'\\') {
            ++backslashes;
        } else if (c == L'"') {
            quoted.append(backslashes * 2 + 1, L'\\');
            quoted.push_back(L'"');
            backslashes = 0;
        } else {
            quoted.append(backslashes, L'\\');
            backslashes = 0;
            quoted.push_back(c);
        }
    }
    quoted.append(backslashes * 2, L'\\');
    quoted.push_back(L'"');
    return wide_to_utf8(quoted);
}

std::optional<std::filesystem::path> find_executable_impl(std::string_view name) {
    const auto input = path_from_utf8(name);
    std::error_code ec;
    if (input.has_parent_path()) {
        if (std::filesystem::is_regular_file(input, ec)) {
            return absolute_normal(input);
        }
        auto with_exe = input;
        if (!with_exe.has_extension()) with_exe += L".exe";
        if (std::filesystem::is_regular_file(with_exe, ec)) {
            return absolute_normal(with_exe);
        }
        return std::nullopt;
    }

    const std::wstring wide = utf8_to_wide(name);
    if (wide.empty()) return std::nullopt;
    std::array<wchar_t, 32768> buffer{};
    DWORD length = SearchPathW(nullptr, wide.c_str(), L".exe",
                               static_cast<DWORD>(buffer.size()), buffer.data(), nullptr);
    if (length == 0) {
        length = SearchPathW(nullptr, wide.c_str(), L".cmd",
                             static_cast<DWORD>(buffer.size()), buffer.data(), nullptr);
    }
    if (length == 0) {
        length = SearchPathW(nullptr, wide.c_str(), L".bat",
                             static_cast<DWORD>(buffer.size()), buffer.data(), nullptr);
    }
    if (length > 0) {
        return std::filesystem::path(std::wstring(buffer.data(), length));
    }
    return std::nullopt;
}

void read_pipe(HANDLE pipe, std::string& capture, std::function<void(std::string_view)> callback) {
    LineSplitter splitter(capture, std::move(callback));
    std::array<char, 8192> buffer{};
    for (;;) {
        DWORD read = 0;
        const BOOL ok = ReadFile(pipe, buffer.data(), static_cast<DWORD>(buffer.size()),
                                 &read, nullptr);
        if (!ok || read == 0) break;
        splitter.feed(std::string_view(buffer.data(), read));
    }
    splitter.finish();
    CloseHandle(pipe);
}

ProcessResult run_process_windows(const std::vector<std::string>& args,
                                  const ProcessOptions& options) {
    ProcessResult result;
    if (args.empty()) {
        result.error = "пустой список аргументов процесса";
        return result;
    }

    auto executable = find_executable_impl(args[0]);
    if (!executable) {
        result.error = "исполняемый файл не найден в PATH: " + args[0];
        return result;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(*executable, ec)) {
        result.error = "исполняемый файл не найден: " + path_to_utf8(*executable);
        return result;
    }

    // CreateProcessW cannot execute .cmd/.bat directly. yt-dlp is normally an
    // .exe, but wrapping makes local pip installations usable too.
    std::vector<std::string> actual_args = args;
    std::filesystem::path application = *executable;
    if (to_lower(executable->extension().string()) == ".cmd" ||
        to_lower(executable->extension().string()) == ".bat") {
        std::string command_line = quote_windows_arg_impl(path_to_utf8(*executable));
        for (std::size_t i = 1; i < args.size(); ++i) {
            command_line += " ";
            command_line += quote_windows_arg_impl(args[i]);
        }
        actual_args = {"C:\\Windows\\System32\\cmd.exe", "/d", "/s", "/c", command_line};
        auto cmd = find_executable_impl("cmd.exe");
        if (cmd) application = *cmd;
    }

    std::string command_line;
    for (const auto& arg : actual_args) {
        if (!command_line.empty()) command_line += " ";
        command_line += quote_windows_arg_impl(arg);
    }

    SECURITY_ATTRIBUTES security{};
    security.nLength = sizeof(security);
    security.bInheritHandle = TRUE;
    security.lpSecurityDescriptor = nullptr;

    HANDLE stdout_read = nullptr;
    HANDLE stdout_write = nullptr;
    HANDLE stderr_read = nullptr;
    HANDLE stderr_write = nullptr;
    if (!CreatePipe(&stdout_read, &stdout_write, &security, 0) ||
        !CreatePipe(&stderr_read, &stderr_write, &security, 0)) {
        result.error = "не удалось создать pipe: " + wide_to_utf8(get_last_error_text(GetLastError()));
        if (stdout_read) CloseHandle(stdout_read);
        if (stdout_write) CloseHandle(stdout_write);
        if (stderr_read) CloseHandle(stderr_read);
        if (stderr_write) CloseHandle(stderr_write);
        return result;
    }
    SetHandleInformation(stdout_read, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(stderr_read, HANDLE_FLAG_INHERIT, 0);

    HANDLE null_input = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = stdout_write;
    startup.hStdError = stderr_write;
    startup.hStdInput = null_input != INVALID_HANDLE_VALUE ? null_input : GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION process{};
    const std::wstring cwd = options.cwd.empty() ? std::wstring{} : utf8_to_wide(path_to_utf8(options.cwd));
    std::wstring mutable_command = utf8_to_wide(command_line);
    std::vector<wchar_t> command_buffer(mutable_command.begin(), mutable_command.end());
    command_buffer.push_back(L'\0');

    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof(info));
    }

    const std::wstring application_path = utf8_to_wide(path_to_utf8(application));
    const BOOL created = CreateProcessW(
        application_path.c_str(), command_buffer.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, nullptr,
        cwd.empty() ? nullptr : cwd.c_str(), &startup, &process);

    if (stdout_write) CloseHandle(stdout_write);
    if (stderr_write) CloseHandle(stderr_write);
    if (null_input != INVALID_HANDLE_VALUE) CloseHandle(null_input);

    if (!created) {
        result.error = "не удалось запустить " + path_to_utf8(application) + ": " +
                       wide_to_utf8(get_last_error_text(GetLastError()));
        CloseHandle(stdout_read);
        CloseHandle(stderr_read);
        if (job) CloseHandle(job);
        return result;
    }
    result.started = true;
    bool job_assigned = false;
    if (job) {
        job_assigned = AssignProcessToJobObject(job, process.hProcess) != 0;
    }

    std::mutex callback_mutex;
    std::thread stdout_thread([&] {
        read_pipe(stdout_read, result.stdout_text, [&](std::string_view line) {
            if (options.on_stdout) {
                std::lock_guard<std::mutex> lock(callback_mutex);
                options.on_stdout(line);
            }
        });
    });
    std::thread stderr_thread([&] {
        read_pipe(stderr_read, result.stderr_text, [&](std::string_view line) {
            if (options.on_stderr) {
                std::lock_guard<std::mutex> lock(callback_mutex);
                options.on_stderr(line);
            }
        });
    });

    const auto started_at = std::chrono::steady_clock::now();
    bool terminated = false;
    for (;;) {
        const DWORD wait = WaitForSingleObject(process.hProcess, 100);
        if (wait == WAIT_OBJECT_0) break;
        if (wait == WAIT_FAILED) {
            result.error = "ожидание процесса завершилось ошибкой";
            terminated = true;
            break;
        }
        if (options.cancel && options.cancel->load()) {
            result.cancelled = true;
            terminated = true;
            break;
        }
        if (options.timeout_sec > 0) {
            const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now() - started_at);
            if (elapsed.count() >= options.timeout_sec) {
                result.timed_out = true;
                terminated = true;
                break;
            }
        }
    }

    if (terminated) {
        if (job && job_assigned) {
            TerminateJobObject(job, 1);
        } else {
            TerminateProcess(process.hProcess, 1);
        }
        WaitForSingleObject(process.hProcess, 5000);
    }

    DWORD exit_code = 1;
    if (GetExitCodeProcess(process.hProcess, &exit_code)) {
        result.exit_code = static_cast<int>(exit_code);
    }
    if (result.cancelled) {
        result.error = "процесс отменён";
    } else if (result.timed_out) {
        result.error = "процесс превысил таймаут";
    } else if (result.exit_code != 0 && result.error.empty()) {
        result.error = "процесс завершился с кодом " + std::to_string(result.exit_code);
    }

    // The child is gone, so the readers will hit EOF. Join before closing the
    // process/job handles.
    if (stdout_thread.joinable()) stdout_thread.join();
    if (stderr_thread.joinable()) stderr_thread.join();

    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    if (job) CloseHandle(job);
    return result;
}

#else // POSIX

std::optional<std::filesystem::path> find_executable_impl(std::string_view name) {
    const auto input = path_from_utf8(name);
    if (input.has_parent_path()) {
        if (access(input.c_str(), X_OK) == 0) {
            return absolute_normal(input);
        }
        return std::nullopt;
    }
    const char* path_env = std::getenv("PATH");
    if (!path_env) return std::nullopt;
    for (const auto& dir : split(path_env, ':')) {
        if (dir.empty()) continue;
        auto candidate = std::filesystem::path(dir) / input;
        if (access(candidate.c_str(), X_OK) == 0) {
            return absolute_normal(candidate);
        }
    }
    return std::nullopt;
}

std::string quote_windows_arg_impl(const std::string& arg) {
    if (arg.find_first_of(" \t\n\v\"") == std::string::npos) {
        return arg;
    }
    std::string quoted = "\"";
    std::size_t backslashes = 0;
    for (char c : arg) {
        if (c == '\\') {
            ++backslashes;
        } else if (c == '"') {
            quoted.append(backslashes * 2 + 1, '\\');
            quoted.push_back('"');
            backslashes = 0;
        } else {
            quoted.append(backslashes, '\\');
            backslashes = 0;
            quoted.push_back(c);
        }
    }
    quoted.append(backslashes * 2, '\\');
    quoted.push_back('"');
    return quoted;
}

void read_pipe(int fd, std::string& capture, std::function<void(std::string_view)> callback) {
    LineSplitter splitter(capture, std::move(callback));
    std::array<char, 8192> buffer{};
    for (;;) {
        const ssize_t read = ::read(fd, buffer.data(), buffer.size());
        if (read < 0 && errno == EINTR) continue;
        if (read <= 0) break;
        splitter.feed(std::string_view(buffer.data(), static_cast<std::size_t>(read)));
    }
    splitter.finish();
    ::close(fd);
}

ProcessResult run_process_posix(const std::vector<std::string>& args,
                                const ProcessOptions& options) {
    ProcessResult result;
    if (args.empty()) {
        result.error = "пустой список аргументов процесса";
        return result;
    }
    auto executable = find_executable_impl(args[0]);
    if (!executable) {
        result.error = "исполняемый файл не найден в PATH: " + args[0];
        return result;
    }

    int stdout_pipe[2]{};
    int stderr_pipe[2]{};
    if (pipe(stdout_pipe) != 0 || pipe(stderr_pipe) != 0) {
        result.error = "не удалось создать pipe";
        return result;
    }

    std::vector<std::string> actual_args = args;
    actual_args[0] = path_to_utf8(*executable);
    std::vector<char*> argv;
    argv.reserve(actual_args.size() + 1);
    for (auto& arg : actual_args) argv.push_back(arg.data());
    argv.push_back(nullptr);

    const pid_t pid = fork();
    if (pid < 0) {
        result.error = "fork завершился ошибкой";
        close(stdout_pipe[0]); close(stdout_pipe[1]);
        close(stderr_pipe[0]); close(stderr_pipe[1]);
        return result;
    }
    if (pid == 0) {
        setpgid(0, 0);
        dup2(stdout_pipe[1], STDOUT_FILENO);
        dup2(stderr_pipe[1], STDERR_FILENO);
        close(stdout_pipe[0]); close(stdout_pipe[1]);
        close(stderr_pipe[0]); close(stderr_pipe[1]);
        if (!options.cwd.empty() && chdir(options.cwd.c_str()) != 0) {
            _exit(127);
        }
        execv(argv[0], argv.data());
        _exit(127);
    }

    result.started = true;
    close(stdout_pipe[1]);
    close(stderr_pipe[1]);

    std::mutex callback_mutex;
    std::thread stdout_thread([&] {
        read_pipe(stdout_pipe[0], result.stdout_text, [&](std::string_view line) {
            if (options.on_stdout) {
                std::lock_guard<std::mutex> lock(callback_mutex);
                options.on_stdout(line);
            }
        });
    });
    std::thread stderr_thread([&] {
        read_pipe(stderr_pipe[0], result.stderr_text, [&](std::string_view line) {
            if (options.on_stderr) {
                std::lock_guard<std::mutex> lock(callback_mutex);
                options.on_stderr(line);
            }
        });
    });

    int status = 0;
    bool terminated = false;
    const auto started_at = std::chrono::steady_clock::now();
    for (;;) {
        const pid_t wait_result = waitpid(pid, &status, WNOHANG);
        if (wait_result == pid) break;
        if (wait_result < 0) {
            result.error = "waitpid завершился ошибкой";
            terminated = true;
            break;
        }
        if (options.cancel && options.cancel->load()) {
            result.cancelled = true;
            terminated = true;
            break;
        }
        if (options.timeout_sec > 0) {
            const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now() - started_at);
            if (elapsed.count() >= options.timeout_sec) {
                result.timed_out = true;
                terminated = true;
                break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    if (terminated) {
        kill(-pid, SIGTERM);
        for (int i = 0; i < 10; ++i) {
            if (waitpid(pid, &status, WNOHANG) == pid) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (waitpid(pid, &status, WNOHANG) == 0) {
            kill(-pid, SIGKILL);
        }
        waitpid(pid, &status, 0);
    }

    if (WIFEXITED(status)) {
        result.exit_code = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        result.exit_code = 128 + WTERMSIG(status);
    }
    if (result.cancelled) {
        result.error = "процесс отменён";
    } else if (result.timed_out) {
        result.error = "процесс превысил таймаут";
    } else if (result.exit_code != 0 && result.error.empty()) {
        result.error = "процесс завершился с кодом " + std::to_string(result.exit_code);
    }

    if (stdout_thread.joinable()) stdout_thread.join();
    if (stderr_thread.joinable()) stderr_thread.join();
    return result;
}

#endif

} // namespace

std::string ProcessResult::output_tail(std::size_t max_chars) const {
    if (!stderr_text.empty()) {
        const std::string tail = tail_impl(stderr_text, max_chars);
        if (!stdout_text.empty() && tail.size() < max_chars) {
            return tail + "\n" + tail_impl(stdout_text, max_chars - tail.size());
        }
        return tail;
    }
    return tail_impl(stdout_text, max_chars);
}

ProcessResult run_process(const std::vector<std::string>& args, const ProcessOptions& options) {
    if (args.empty()) {
        ProcessResult result;
        result.error = "пустой список аргументов процесса";
        return result;
    }
#ifdef _WIN32
    return run_process_windows(args, options);
#else
    return run_process_posix(args, options);
#endif
}

std::optional<std::filesystem::path> find_executable(std::string_view name) {
#ifdef _WIN32
    return find_executable_impl(name);
#else
    return find_executable_impl(name);
#endif
}

bool command_exists(std::string_view name) {
    return find_executable(name).has_value();
}

std::string quote_windows_arg(const std::string& arg) {
    return quote_windows_arg_impl(arg);
}

} // namespace tiktokcliper
