#include "LspTransport.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <span>
#include <string_view>
#include <thread>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <pthread.h>
#include <spawn.h>
#if defined(__linux__) && defined(__GLIBC__)
#include <sys/stat.h>
#include <sys/statvfs.h>
#endif
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace Editor {
namespace {
using Path = std::filesystem::path;
constexpr std::size_t maxPacket = 16 * 1024 * 1024;
constexpr std::size_t maxHeader = 8192;

class MessageQueue {
    std::deque<std::string> messages_;
    std::size_t bytes_{};

  public:
    bool push(std::string&& json) {
        if (messages_.size() >= LspTransport::maxMessages || json.size() > LspTransport::maxQueued - bytes_)
            return false;
        bytes_ += json.size();
        messages_.push_back(std::move(json));
        return true;
    }

    bool pop(std::string& json) {
        if (messages_.empty()) return false;
        bytes_ -= messages_.front().size();
        json = std::move(messages_.front());
        messages_.pop_front();
        return true;
    }

    bool empty() const { return messages_.empty(); }
};

class PacketReader {
    std::string header_, json_;
    std::size_t length_{};

    bool parse() {
        std::string_view fields = header_;
        while (fields.size() > 2) {
            const auto end = fields.find("\r\n");
            const auto line = fields.substr(0, end);
            fields.remove_prefix(end + 2);
            const auto colon = line.find(':');
            if (colon == 0 || colon == line.npos) return false;
            if (!std::ranges::equal(line.substr(0, colon), std::string_view("content-length"),
                                    [](char a, char b) { return (a >= 'A' && a <= 'Z' ? a - 'A' + 'a' : a) == b; }))
                continue;
            if (length_) return false;
            auto value = line.substr(colon + 1);
            while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.remove_prefix(1);
            while (!value.empty() && (value.back() == ' ' || value.back() == '\t')) value.remove_suffix(1);
            const auto [ptr, error] = std::from_chars(value.data(), value.data() + value.size(), length_);
            if (error != std::errc{} || ptr != value.data() + value.size() || !length_ || length_ > maxPacket)
                return false;
        }
        return length_ != 0;
    }

  public:
    bool incomplete() const { return length_ || !header_.empty(); }

    const char* accept(std::string_view chunk, auto&& enqueue) {
        while (!chunk.empty()) {
            if (!length_) {
                header_.push_back(chunk.front());
                chunk.remove_prefix(1);
                if (header_.size() > maxHeader) return "LSP header too large";
                if (!header_.ends_with("\r\n\r\n")) continue;
                if (!parse()) return "Invalid LSP Content-Length";
                header_.clear();
                json_.reserve(length_);
            }
            const auto size = std::min(chunk.size(), length_ - json_.size());
            json_.append(chunk.data(), size);
            chunk.remove_prefix(size);
            if (json_.size() == length_) {
                if (!enqueue(std::move(json_))) return "LSP receive queue full";
                json_.clear();
                length_ = 0;
            }
        }
        return nullptr;
    }
};

#if defined(_WIN32)
bool appendArgument(std::wstring& command, const std::string& argument) {
    if (argument.size() >= 32767) return false;
    const int size =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, argument.data(), int(argument.size()), nullptr, 0);
    if (!size && !argument.empty()) return false;
    std::wstring value(size, L'\0');
    if (size && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, argument.data(), int(argument.size()),
                                     value.data(), size))
        return false;
    command += L" \"";
    std::size_t slashes{};
    for (auto c : value) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        command.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        command += c;
        slashes = 0;
    }
    command.append(slashes * 2, L'\\');
    command += L'"';
    return command.size() < 32767;
}

class Server {
    struct Handle {
        HANDLE value{};
        ~Handle() {
            if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value);
        }
    } process_, job_, input_, output_;

  public:
    bool launch(const Path& file, const std::vector<std::string>& arguments, const Path& cwd, LspLaunch,
                std::atomic_bool&) {
        Path executable = file;
        if (!file.has_parent_path()) {
            wchar_t resolved[32768];
            const DWORD size =
                SearchPathW(_wgetenv(L"PATH"), file.c_str(), L".exe", std::size(resolved), resolved, nullptr);
            if (!size || size >= std::size(resolved)) return false;
            executable = resolved;
        } else if (file.is_relative()) {
            executable = cwd / file;
        }
        std::wstring command = L"\"" + executable.native() + L"\"";
        for (const auto& arg : arguments)
            if (!appendArgument(command, arg)) return false;
        SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        Handle reader, writer;
        Handle log{CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &security, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, nullptr)};
        DWORD mode = PIPE_NOWAIT;
        if (log.value == INVALID_HANDLE_VALUE || !CreatePipe(&reader.value, &input_.value, &security, 65536) ||
            !CreatePipe(&output_.value, &writer.value, &security, 65536) ||
            !SetNamedPipeHandleState(input_.value, &mode, nullptr, nullptr) ||
            !SetHandleInformation(input_.value, HANDLE_FLAG_INHERIT, 0) ||
            !SetHandleInformation(output_.value, HANDLE_FLAG_INHERIT, 0))
            return false;
        job_.value = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!job_.value ||
            !SetInformationJobObject(job_.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
            return false;
        STARTUPINFOEXW info{};
        info.StartupInfo.cb = sizeof(info);
        info.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        info.StartupInfo.hStdInput = reader.value;
        info.StartupInfo.hStdOutput = writer.value;
        info.StartupInfo.hStdError = log.value;
        SIZE_T bytes{};
        InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
        std::vector<std::byte> attributes(bytes);
        info.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
        if (!InitializeProcThreadAttributeList(info.lpAttributeList, 1, 0, &bytes)) return false;
        HANDLE handles[]{reader.value, writer.value, log.value};
        PROCESS_INFORMATION child{};
        const bool created = UpdateProcThreadAttribute(info.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                                       handles, sizeof(handles), nullptr, nullptr) &&
                             CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE,
                                            EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_SUSPENDED,
                                            nullptr, cwd.empty() ? nullptr : cwd.c_str(), &info.StartupInfo, &child);
        DeleteProcThreadAttributeList(info.lpAttributeList);
        if (!created) return false;
        process_.value = child.hProcess;
        Handle thread{child.hThread};
        if (!AssignProcessToJobObject(job_.value, child.hProcess) || ResumeThread(child.hThread) == DWORD(-1)) {
            TerminateProcess(child.hProcess, 1);
            return false;
        }
        return true;
    }

    int read(std::span<char> buffer) const {
        DWORD available{}, count{};
        if (!PeekNamedPipe(output_.value, nullptr, 0, nullptr, &available, nullptr)) return -1;
        if (!available) return 0;
        return ReadFile(output_.value, buffer.data(), std::min(available, DWORD(buffer.size())), &count, nullptr)
                   ? int(count)
                   : -1;
    }

    int write(std::string_view bytes) const {
        DWORD count{};
        if (WriteFile(input_.value, bytes.data(), DWORD(bytes.size()), &count, nullptr)) return int(count);
        return GetLastError() == ERROR_PIPE_BUSY ? 0 : -1;
    }

    bool exited() const { return WaitForSingleObject(process_.value, 0) == WAIT_OBJECT_0; }

    ~Server() {
        if (process_.value) {
            TerminateJobObject(job_.value, 1);
            WaitForSingleObject(process_.value, 100);
        }
    }
};
#else
#if defined(__linux__) && defined(__GLIBC__)
bool trustedLibrary(const Path& library) {
    struct stat root{};
    if (::stat("/", &root)) return false;
    for (auto path = library; path.has_relative_path(); path = path.parent_path()) {
        struct stat info{};
        if (::lstat(path.c_str(), &info) || info.st_uid != root.st_uid || (info.st_mode & (S_IWGRP | S_IWOTH)))
            return false;
        if (path == library ? !S_ISREG(info.st_mode) : !S_ISDIR(info.st_mode)) return false;
        if (info.st_uid != 0) {
            struct statvfs mount{};
            if (::statvfs(path.c_str(), &mount) || !(mount.f_flag & ST_RDONLY)) return false;
        }
    }
    return !::access(library.c_str(), R_OK);
}

const char* systemJemalloc() {
    constexpr const char* libraries[]{
#if defined(__x86_64__)
        "/usr/lib/x86_64-linux-gnu/libjemalloc.so.2",
#elif defined(__aarch64__)
        "/usr/lib/aarch64-linux-gnu/libjemalloc.so.2",
#elif defined(__i386__)
        "/usr/lib/i386-linux-gnu/libjemalloc.so.2",
#elif defined(__arm__) && defined(__ARM_PCS_VFP)
        "/usr/lib/arm-linux-gnueabihf/libjemalloc.so.2",
#endif
#if defined(__LP64__)
        "/usr/lib64/libjemalloc.so.2",
#endif
        "/usr/lib/libjemalloc.so.2"};
    for (auto file : libraries)
        if (trustedLibrary(file)) return file;
    return nullptr;
}

class LaunchEnvironment {
    std::string preload_, config_;
    std::vector<char*> entries_;

  public:
    explicit LaunchEnvironment(LspLaunch launch) {
        if (launch != LspLaunch::PreferJemalloc || std::getenv("LD_PRELOAD") || std::getenv("MALLOC_CONF")) return;
        const auto* file = systemJemalloc();
        if (!file) return;
        preload_ = std::string("LD_PRELOAD=") + file;
        config_ = "MALLOC_CONF=background_thread:true,dirty_decay_ms:500,muzzy_decay_ms:0,narenas:2";
        for (auto entry = environ; entry && *entry; ++entry) entries_.push_back(*entry);
        entries_.insert(entries_.end(), {preload_.data(), config_.data(), nullptr});
    }

    bool optimized() const { return !entries_.empty(); }
    char** data() { return optimized() ? entries_.data() : environ; }
};
#endif

class Server {
    struct Pipe {
        int ends[2]{-1, -1};

        bool open(unsigned parent) {
#if defined(__linux__)
            if (::pipe2(ends, O_CLOEXEC)) return false;
#else
            if (::pipe(ends)) return false;
            for (int fd : ends)
                if (fcntl(fd, F_SETFD, FD_CLOEXEC)) return false;
#endif
            for (int& fd : ends) {
                if (fd > STDERR_FILENO) continue;
                const int copy = fcntl(fd, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
                if (copy < 0) return false;
                ::close(std::exchange(fd, copy));
            }
            return !fcntl(ends[parent], F_SETFL, O_NONBLOCK);
        }

        void close(unsigned i) {
            if (ends[i] >= 0) ::close(std::exchange(ends[i], -1));
        }
        ~Pipe() {
            close(0);
            close(1);
        }
    } input_, output_;
    pid_t child_{-1};

  public:
    bool launch(const Path& file, const std::vector<std::string>& arguments, const Path& cwd,
                [[maybe_unused]] LspLaunch launch, [[maybe_unused]] std::atomic_bool& optimized) {
        if (!input_.open(1) || !output_.open(0)) return false;
        std::vector<char*> argv{const_cast<char*>(file.c_str())};
        for (const auto& arg : arguments) argv.push_back(const_cast<char*>(arg.c_str()));
        argv.push_back(nullptr);
#if defined(__linux__) && defined(__GLIBC__)
        LaunchEnvironment environment(launch);
        auto envp = environment.data();
#else
        auto envp = environ;
#endif
        posix_spawnattr_t attributes;
        posix_spawn_file_actions_t actions;
        if (posix_spawnattr_init(&attributes)) return false;
        if (posix_spawn_file_actions_init(&actions)) {
            posix_spawnattr_destroy(&attributes);
            return false;
        }
        pid_t child{};
        const bool created = !posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP) &&
                             !posix_spawnattr_setpgroup(&attributes, 0) &&
                             (cwd.empty() || !posix_spawn_file_actions_addchdir_np(&actions, cwd.c_str())) &&
                             !posix_spawn_file_actions_adddup2(&actions, input_.ends[0], STDIN_FILENO) &&
                             !posix_spawn_file_actions_adddup2(&actions, output_.ends[1], STDOUT_FILENO) &&
                             !posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0) &&
#if defined(__GLIBC__)
#if __GLIBC_PREREQ(2, 34)
                             !posix_spawn_file_actions_addclosefrom_np(&actions, 3) &&
#endif
#endif
                             !posix_spawnp(&child, file.c_str(), &actions, &attributes, argv.data(), envp);
        posix_spawn_file_actions_destroy(&actions);
        posix_spawnattr_destroy(&attributes);
        if (!created) return false;
#if defined(__linux__) && defined(__GLIBC__)
        if (environment.optimized()) optimized.store(true);
#endif
        child_ = child;
        input_.close(0);
        output_.close(1);
        sigset_t blocked;
        sigemptyset(&blocked);
        sigaddset(&blocked, SIGPIPE);
        return !pthread_sigmask(SIG_BLOCK, &blocked, nullptr);
    }

    int read(std::span<char> buffer) const {
        const auto n = ::read(output_.ends[0], buffer.data(), buffer.size());
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) return 0;
        return n > 0 ? int(n) : -1;
    }

    int write(std::string_view bytes) const {
        const auto n = ::write(input_.ends[1], bytes.data(), bytes.size());
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) return 0;
        return int(n);
    }

    bool exited() const {
        siginfo_t info{};
        return waitid(P_PID, child_, &info, WEXITED | WNOWAIT | WNOHANG) ? errno == ECHILD : info.si_pid == child_;
    }

    ~Server() {
        if (child_ < 1) return;
        kill(-child_, SIGKILL);
        while (waitpid(child_, nullptr, 0) < 0 && errno == EINTR) {
        }
    }
};
#endif
}

struct LspTransport::State {
    std::mutex lock;
    std::condition_variable wake;
    std::atomic_bool active{}, stopping{}, optimized{};
    MessageQueue outgoing, incoming;
    std::string failure;
    std::thread worker;

    const char* exchange(Server& server, const Receive& receive) {
        PacketReader reader;
        std::array<char, 32768> buffer;
        std::string header, json;
        std::string_view pending;
        bool exited = false;
        while (!stopping.load()) {
            const int count = server.read(buffer);
            if (count < 0 || (!count && exited))
                return reader.incomplete() ? "Incomplete LSP packet" : "Language server disconnected";
            if (count) {
                auto error = reader.accept({buffer.data(), std::size_t(count)}, [&](std::string&& packet) {
                    if (receive) return receive(std::move(packet));
                    std::lock_guard guard(lock);
                    return incoming.push(std::move(packet));
                });
                if (error) return error;
            } else if (server.exited()) {
                exited = true;
                continue;
            }
            if (pending.empty()) {
                bool queued;
                {
                    std::lock_guard guard(lock);
                    queued = outgoing.pop(json);
                }
                if (queued) {
                    header = "Content-Length: " + std::to_string(json.size()) + "\r\n\r\n";
                    pending = header;
                }
            }
            if (!pending.empty() && !exited) {
                const int sent = server.write(pending.substr(0, 8192));
                if (sent < 0) {
                    exited = true;
                    continue;
                }
                if (sent) {
                    pending.remove_prefix(sent);
                    if (pending.empty()) {
                        if (!header.empty()) {
                            pending = json;
                            header.clear();
                        } else {
                            pending = {};
                            std::string{}.swap(json);
                        }
                    }
                    continue;
                }
            }
            if (!count) {
                std::unique_lock guard(lock);
                wake.wait_for(guard, std::chrono::milliseconds(6),
                              [&] { return stopping.load() || (pending.empty() && !outgoing.empty()); });
            }
        }
        return nullptr;
    }

    void run(const Path& executable, std::vector<std::string> arguments, const Path& cwd, LspLaunch launch,
             Prepare prepare, Receive receive) {
        const char* error{};
        {
            std::jthread refresh;
            if (prepare && !stopping.load()) refresh = prepare(arguments, stopping);
            if (!stopping.load()) {
                Server server;
                error = server.launch(executable, arguments, cwd, launch, optimized) ? exchange(server, receive)
                                                                                   : "Cannot launch language server";
            }
        }
        std::lock_guard guard(lock);
        if (error && !stopping.load()) failure = error;
        outgoing = {};
        active.store(false);
    }
};

LspTransport::LspTransport() : state_(std::make_unique<State>()) {}
LspTransport::~LspTransport() {
    stop();
}

bool LspTransport::start(const Path& executable, const std::vector<std::string>& arguments, const Path& cwd,
                         LspLaunch launch, Prepare prepare, Receive receive) {
    auto& state = *state_;
    if (running()) return false;
    if (state.worker.joinable()) state.worker.join();
    {
        std::lock_guard guard(state.lock);
        state.failure.clear();
        state.optimized.store(false);
        state.incoming = {};
        if (executable.empty() || executable.native().find(Path::value_type{}) != Path::string_type::npos ||
            cwd.native().find(Path::value_type{}) != Path::string_type::npos ||
            std::ranges::any_of(arguments, [](const auto& arg) { return arg.find('\0') != arg.npos; })) {
            state.failure = "Invalid language server command";
            return false;
        }
        state.stopping.store(false);
        state.active.store(true);
    }
    state.worker = std::thread(&State::run, &state, executable, arguments, cwd, launch, std::move(prepare),
                               std::move(receive));
    return true;
}

bool LspTransport::send(std::string json) {
    if (json.empty() || json.size() > maxPacket) return false;
    auto& state = *state_;
    {
        std::lock_guard guard(state.lock);
        if (!running() || state.stopping.load() || !state.outgoing.push(std::move(json))) return false;
    }
    state.wake.notify_one();
    return true;
}

bool LspTransport::poll(std::string& json) {
    std::lock_guard guard(state_->lock);
    return state_->incoming.pop(json);
}

bool LspTransport::running() const {
    return state_->active.load();
}

bool LspTransport::optimized() const {
    return state_->optimized.load();
}

std::string LspTransport::error() const {
    std::lock_guard guard(state_->lock);
    return state_->failure;
}

void LspTransport::stop() {
    auto& state = *state_;
    if (!state.worker.joinable()) return;
    {
        std::lock_guard guard(state.lock);
        state.stopping.store(true);
    }
    state.wake.notify_one();
    state.worker.join();
    std::lock_guard guard(state.lock);
    state.incoming = {};
}
}
