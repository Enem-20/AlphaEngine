#include "ReflectionCheck.hpp"
#include "../core/Utf8.hpp"

#include <Alpha/Contracts/Result.hpp>
#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cctype>
#include <condition_variable>
#include <cstdint>
#include <fstream>
#include <mutex>
#include <thread>
#include <utility>

#if defined(ALPHA_EDITOR_GXX)
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#endif

namespace Editor {
namespace {
namespace fs = std::filesystem;
using Result = ReflectionCheck::Result;
using Args = std::vector<std::string>;

struct Request {
    fs::path build, file;
    std::string text;
    unsigned revision;
};

#ifdef ALPHA_EDITOR_GXX
fs::path pathFromUtf8(std::string_view name) {
    auto text = name;
    char32_t point{};
    while (!text.empty())
        if (!Utf8::next(text, point)) return {};
    return fs::path(std::u8string_view(reinterpret_cast<const char8_t*>(name.data()), name.size()));
}

std::string utf8(const fs::path& path) {
    auto value = path.generic_u8string();
    return {reinterpret_cast<const char*>(value.data()), value.size()};
}

struct Scratch {
    fs::path directory;
    bool create(const fs::path& build, std::string_view text) {
        const auto id = std::chrono::steady_clock::now().time_since_epoch().count();
        auto temp = build / ("alpha-check-" + std::to_string(id));
        std::error_code ec;
        if (!fs::create_directory(temp, ec)) return false;
        directory = std::move(temp);
        std::ofstream out(directory / "input.hpp", std::ios::binary);
        out.write(text.data(), text.size());
        out.close();
        if (!out) return false;
        std::ofstream wrapper(directory / "input.cpp");
        wrapper << "#include \"input.hpp\"\n";
        wrapper.close();
        return bool(wrapper);
    }
    ~Scratch() {
        if (directory.empty()) return;
        std::error_code ec;
        fs::remove(directory / "input.cpp", ec);
        fs::remove(directory / "input.hpp", ec);
        fs::remove(directory, ec);
    }
};

bool gameOptions(const fs::path& build, Args& args) {
    auto path = build / "alpha-reflection-CXX";
    std::error_code ec;
    if (!fs::is_regular_file(path, ec) || fs::file_size(path, ec) > 65536 || ec) return false;
    std::ifstream input(path);
    bool sdk{}, module{};
    for (std::string line; std::getline(input, line);) {
        if (line.ends_with('\r')) line.pop_back();
        if (line.empty()) continue;
        if (line.contains('\0') || line.size() > 8192 || args.size() >= 1024) return false;
        if (line.starts_with('I') && pathFromUtf8(std::string_view(line).substr(1)).is_absolute()) {
            sdk = true;
            args.emplace_back("-" + line);
        } else if (line.starts_with('D')) {
            auto name = std::string_view(line).substr(1, line.find('=') - 1);
            if (name.empty() || name.find_first_not_of(
                                    "_abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != name.npos)
                return false;
            module |= line == "DALPHA_PLAY_MODULE=1";
            args.emplace_back("-" + line);
        } else if (line == "-fno-exceptions" || line == "-fno-rtti")
            args.push_back(std::move(line));
        else
            return false;
    }
    return input.eof() && sdk && module;
}

class CompilerProcess {
#ifdef _WIN32
    struct Handle {
        HANDLE value{};
        ~Handle() {
            if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value);
        }
    } process_, job_, pipe_;

    static bool argument(std::wstring& line, const std::string& text) {
        const auto value = pathFromUtf8(text);
        if (value.empty()) return false;
        if (!line.empty()) line += L' ';
        line += L'"';
        std::size_t slashes{};
        for (wchar_t c : value.native()) {
            if (c == L'\\') {
                ++slashes;
                continue;
            }
            line.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
            line += c;
            slashes = 0;
        }
        line.append(slashes * 2, L'\\');
        line += L'"';
        return line.size() < 32767;
    }
    bool launch(const Args& args) {
        std::wstring line;
        for (const auto& arg : args)
            if (!argument(line, arg)) return false;
        SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        Handle input{CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &security,
                                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
        Handle writer;
        if (input.value == INVALID_HANDLE_VALUE || !CreatePipe(&pipe_.value, &writer.value, &security, 65536) ||
            !SetHandleInformation(pipe_.value, HANDLE_FLAG_INHERIT, 0)) return false;
        job_.value = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!job_.value ||
            !SetInformationJobObject(job_.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
            return false;
        STARTUPINFOEXW info{};
        info.StartupInfo.cb = sizeof(info);
        info.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        info.StartupInfo.hStdInput = input.value;
        info.StartupInfo.hStdOutput = info.StartupInfo.hStdError = writer.value;
        SIZE_T size{};
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        std::vector<std::byte> storage(size);
        info.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if (!InitializeProcThreadAttributeList(info.lpAttributeList, 1, 0, &size)) return false;
        HANDLE handles[]{input.value, writer.value};
        PROCESS_INFORMATION child{};
        const bool created =
            UpdateProcThreadAttribute(info.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles,
                                      sizeof(handles), nullptr, nullptr) &&
            CreateProcessW(pathFromUtf8(args.front()).c_str(), line.data(), nullptr, nullptr, TRUE,
                           CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr,
                           &info.StartupInfo, &child);
        DeleteProcThreadAttributeList(info.lpAttributeList);
        if (!created) return false;
        process_.value = child.hProcess;
        Handle thread{child.hThread};
        if (!AssignProcessToJobObject(job_.value, process_.value) || ResumeThread(thread.value) == DWORD(-1)) {
            TerminateProcess(process_.value, 1);
            return false;
        }
        return true;
    }
    std::size_t read(char* buffer, std::size_t size) const {
        DWORD available{}, bytes{};
        if (!PeekNamedPipe(pipe_.value, nullptr, 0, nullptr, &available, nullptr) || !available) return 0;
        return ReadFile(pipe_.value, buffer, std::min(DWORD(size), available), &bytes, nullptr) ? bytes : 0;
    }
    std::optional<int> poll() {
        if (WaitForSingleObject(process_.value, 4) == WAIT_TIMEOUT) return {};
        DWORD code{};
        return GetExitCodeProcess(process_.value, &code) ? int(code) : -1;
    }
    void terminate() {
        TerminateJobObject(job_.value, 1);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info{};
        while (QueryInformationJobObject(job_.value, JobObjectBasicAccountingInformation, &info, sizeof(info), nullptr) &&
               info.ActiveProcesses && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
#else
    struct Descriptor {
        int fd{-1};
        ~Descriptor() { if (fd >= 0) ::close(fd); }
    } pipe_;
    pid_t child_{};

    bool launch(Args& args) {
        std::vector<char*> argv;
        for (auto& arg : args) argv.push_back(arg.data());
        argv.push_back(nullptr);
        int descriptors[2];
#if defined(__linux__)
        if (::pipe2(descriptors, O_CLOEXEC)) return false;
#else
        if (::pipe(descriptors)) return false;
#endif
        pipe_.fd = descriptors[0];
        Descriptor writer{descriptors[1]};
        if (fcntl(pipe_.fd, F_SETFL, O_NONBLOCK)) return false;
#if !defined(__linux__)
        if (fcntl(pipe_.fd, F_SETFD, FD_CLOEXEC) || fcntl(writer.fd, F_SETFD, FD_CLOEXEC)) return false;
#endif
        posix_spawn_file_actions_t files{};
        if (posix_spawn_file_actions_init(&files)) return false;
        posix_spawnattr_t attributes{};
        if (posix_spawnattr_init(&attributes)) {
            posix_spawn_file_actions_destroy(&files);
            return false;
        }
        const bool launched =
            !posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP) &&
            !posix_spawnattr_setpgroup(&attributes, 0) &&
            !posix_spawn_file_actions_adddup2(&files, writer.fd, STDOUT_FILENO) &&
            !posix_spawn_file_actions_adddup2(&files, writer.fd, STDERR_FILENO) &&
            !posix_spawn_file_actions_addopen(&files, STDIN_FILENO, "/dev/null", O_RDONLY, 0) &&
            !posix_spawn(&child_, argv.front(), &files, &attributes, argv.data(), environ);
        posix_spawnattr_destroy(&attributes);
        posix_spawn_file_actions_destroy(&files);
        return launched;
    }
    std::size_t read(char* buffer, std::size_t size) const {
        ssize_t n;
        do n = ::read(pipe_.fd, buffer, size); while (n < 0 && errno == EINTR);
        return n > 0 ? std::size_t(n) : 0;
    }
    std::optional<int> poll() {
        int status{};
        const auto pid = ::waitpid(child_, &status, WNOHANG);
        if (pid == child_) return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        if (pid < 0 && errno != EINTR) return -1;
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
        return {};
    }
    void terminate() {
        ::kill(-child_, SIGKILL);
        while (::waitpid(child_, nullptr, 0) == -1 && errno == EINTR) {}
    }
#endif

  public:
    Alpha::Engine::Status run(Args& args, std::string& output, auto&& stopped) {
        using Alpha::Engine::fail;
        if (!launch(args)) return fail("Cannot start C++26 compiler");
        constexpr std::size_t limit = 128 * 1024;
        char buffer[8192];
        std::optional<int> code;
        for (;;) {
            if (stopped()) {
                if (!code) terminate();
                return fail("C++26 check cancelled");
            }
            if (const auto n = read(buffer, sizeof(buffer))) {
                output.append(buffer, std::min(n, limit - output.size()));
                if (!code || output.size() < limit) continue;
            }
            if (code) break;
            code = poll();
        }
        if (*code) return fail("C++26 compiler exited with code " + std::to_string(*code));
        return {};
    }
};

struct Diagnostics {
    std::string bytes;
    static bool number(std::string_view& s, unsigned& value) {
        const auto end = s.data() + s.size();
        const auto [next, error] = std::from_chars(s.data(), end, value);
        if (error != std::errc{} || !value || next == end || *next != ':') return false;
        s.remove_prefix(next + 1 - s.data());
        return true;
    }
    void read(Result& result, std::string file, const Alpha::Engine::Status& status) const {
        auto rest = std::string_view(bytes);
        std::string_view failure;
        file += ':';
        while (!rest.empty() && result.issues.size() < 32) {
            auto line = rest.substr(0, rest.find('\n'));
            rest.remove_prefix(std::min(line.size() + 1, rest.size()));
            if (line.ends_with('\r')) line.remove_suffix(1);
            if (failure.empty() && line.contains("error:")) failure = line;
            if (!line.starts_with(file)) continue;
            line.remove_prefix(file.size());
            ReflectionCheck::Issue issue;
            if (!number(line, issue.line) || !number(line, issue.column)) continue;
            if (line.starts_with(" ")) line.remove_prefix(1);
            if (line.starts_with("note:") || line.starts_with("required from")) continue;
            issue.warning = line.starts_with("warning:");
            if (!issue.warning && !line.starts_with("error:") && !line.starts_with("fatal error:")) continue;
            line.remove_prefix(line.find(':') + 1);
            if (line.starts_with(' ')) line.remove_prefix(1);
            issue.message = line.substr(0, 2048);
            result.issues.push_back(std::move(issue));
        }
        if (!status && std::ranges::none_of(result.issues, [](const auto& issue) { return !issue.warning; }))
            result.error = failure.empty() ? status.error() : std::string(failure.substr(0, 2048));
    }
};

#endif

Result inspect(const Request& request, [[maybe_unused]] const fs::path& compiler, [[maybe_unused]] auto&& stopped) {
    Result result{request.file, request.revision, {}, {}};
#ifdef ALPHA_EDITOR_GXX
    Args args{utf8(compiler),
              "-std=gnu++26",
              "-freflection",
              "-fsyntax-only",
              "-fdiagnostics-plain-output",
              "-fdiagnostics-column-unit=byte",
              "-fmessage-length=0",
              "-fmax-errors=16",
              "-ftemplate-backtrace-limit=4",
              "-ftemplate-depth=900",
              "-fconstexpr-depth=512",
              "-fconstexpr-ops-limit=33554432",
              "-iquote" + utf8(request.file.parent_path())};
    Scratch scratch;
    std::error_code ec;
    if (!compiler.is_absolute() || !fs::is_regular_file(compiler, ec))
        result.error = "The editor GCC compiler is unavailable";
    else if (!request.build.is_absolute() || !request.file.is_absolute() || !gameOptions(request.build, args))
        result.error = "Configure the editor game target to check C++26 reflection";
    else if (!scratch.create(request.build, request.text))
        result.error = "Cannot stage C++26 source";
    else {
        args.push_back(utf8(scratch.directory / "input.cpp"));
        if (stopped()) return result;
        Diagnostics output;
        auto status = CompilerProcess{}.run(args, output.bytes, stopped);
        output.read(result, utf8(scratch.directory / "input.hpp"), status);
    }
#else
    result.error = "C++26 reflection checking requires GCC";
#endif
    return result;
}
}

struct ReflectionCheck::State {
    fs::path compiler;
    std::mutex mutex;
    std::condition_variable_any changed;
    std::optional<Request> queued;
    std::optional<Result> completed;
    std::atomic_uint64_t generation{};
    explicit State(fs::path path) : compiler(std::move(path)) {}
    std::jthread worker{[this](std::stop_token stop) {
        std::unique_lock lock(mutex);
        while (changed.wait(lock, stop, [&] { return queued.has_value(); }) && !stop.stop_requested()) {
            auto request = std::exchange(queued, {});
            const auto current = generation.load();
            lock.unlock();
            auto result = inspect(*request, compiler, [&] {
                return stop.stop_requested() || current != generation.load();
            });
            lock.lock();
            if (current == generation) completed = std::move(result);
        }
    }};
};

ReflectionCheck::ReflectionCheck() = default;
ReflectionCheck::ReflectionCheck(fs::path compiler) : state_(std::make_unique<State>(std::move(compiler))) {}
ReflectionCheck::~ReflectionCheck() = default;

bool ReflectionCheck::uses(std::string_view text) {
    if (!text.contains("^^") && !text.contains("[:") && !text.contains("[[=") && !text.contains("std::meta") &&
        !text.contains("template") && !text.contains("<meta>"))
        return false;
    auto boundary = [&](std::size_t i) {
        return i >= text.size() || (text[i] != '_' && !std::isalnum(static_cast<unsigned char>(text[i])));
    };
    for (std::size_t i = 0; i < text.size();) {
        const auto tail = text.substr(i);
        if (tail.starts_with("//"))
            i = text.find('\n', i + 2);
        else if (tail.starts_with("/*")) {
            const auto end = text.find("*/", i + 2);
            if (end == text.npos) return false;
            i = end + 2;
        } else if (text[i] == '"') {
            ++i;
            while (i < text.size() && text[i] != '\n') {
                if (text[i++] == '"') break;
                if (text[i - 1] == '\\' && i < text.size()) ++i;
            }
        } else {
            if (tail.starts_with("^^") || (tail.starts_with("[:") && !tail.starts_with("[::")) ||
                tail.starts_with("[[=") || tail.starts_with("<meta>") ||
                (tail.starts_with("std::meta") && boundary(i + 9)))
                return true;
            if (tail.starts_with("template") && (!i || boundary(i - 1))) {
                const auto at = tail.find_first_not_of(" \t\r\n", 8);
                if (at != tail.npos && at > 8 && tail.substr(at).starts_with("for") && boundary(i + at + 3))
                    return true;
            }
            ++i;
        }
    }
    return false;
}

void ReflectionCheck::request(const fs::path& build, const fs::path& file, std::string_view text, unsigned revision) {
    if (!state_) {
#ifdef ALPHA_EDITOR_GXX
        state_ = std::make_unique<State>(pathFromUtf8(ALPHA_EDITOR_GXX));
#else
        state_ = std::make_unique<State>(fs::path{});
#endif
    }
    std::lock_guard lock(state_->mutex);
    ++state_->generation;
    state_->completed.reset();
    if (text.size() > 1024 * 1024) {
        state_->queued.reset();
        state_->completed = Result{file, revision, {}, "C++26 check paused above 1 MiB"};
        return;
    }
    state_->queued.emplace(build, file, std::string(text), revision);
    state_->changed.notify_one();
}

void ReflectionCheck::cancel() {
    if (!state_) return;
    std::lock_guard lock(state_->mutex);
    ++state_->generation;
    state_->queued.reset();
    state_->completed.reset();
}

std::optional<ReflectionCheck::Result> ReflectionCheck::poll() {
    if (!state_) return {};
    std::lock_guard lock(state_->mutex);
    return std::exchange(state_->completed, {});
}
}
