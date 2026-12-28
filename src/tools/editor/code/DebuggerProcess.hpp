#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <span>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__unix__) || defined(__APPLE__)
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace Editor {
class DebuggerProcess {
    using Path = std::filesystem::path;
    using Status = Alpha::Engine::Status;
#if defined(_WIN32)
    struct Handle {
        HANDLE value{};
        ~Handle() { if (value) CloseHandle(value); }
    } process_, job_, in_, out_;

    Status launch(const Path& file, const Path& directory) {
        using Alpha::Engine::fail;
        wchar_t gdb[32768];
        auto n = SearchPathW(_wgetenv(L"PATH"), L"gdb.exe", nullptr, std::size(gdb), gdb, nullptr);
        if (!n || n >= std::size(gdb)) return fail("Install GDB and add it to PATH");
        SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        Handle reader, writer;
        DWORD mode = PIPE_NOWAIT;
        if (!CreatePipe(&reader.value, &in_.value, &security, 65536) ||
            !CreatePipe(&out_.value, &writer.value, &security, 65536) ||
            !SetNamedPipeHandleState(in_.value, &mode, nullptr, nullptr) ||
            !SetHandleInformation(in_.value, HANDLE_FLAG_INHERIT, 0) ||
            !SetHandleInformation(out_.value, HANDLE_FLAG_INHERIT, 0))
            return fail("Cannot open GDB pipes");
        job_.value = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!job_.value || !SetInformationJobObject(job_.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
            return fail("Cannot isolate the debugger process");
        STARTUPINFOEXW info{};
        info.StartupInfo.cb = sizeof(info);
        info.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        info.StartupInfo.hStdInput = reader.value;
        info.StartupInfo.hStdOutput = info.StartupInfo.hStdError = writer.value;
        SIZE_T bytes{};
        InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
        std::vector<std::byte> attributes(bytes);
        info.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
        if (!InitializeProcThreadAttributeList(info.lpAttributeList, 1, 0, &bytes))
            return fail("Cannot initialize GDB handles");
        HANDLE inherited[]{reader.value, writer.value};
        const bool mapped = UpdateProcThreadAttribute(info.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                                       inherited, sizeof(inherited), nullptr, nullptr);
        std::wstring args = L"gdb.exe --quiet --nx --interpreter=mi2 -iex \"set auto-load off\" "
                            L"-iex \"set debuginfod enabled off\" -iex \"set confirm off\" --args \"" + file.native() + L"\"";
        PROCESS_INFORMATION child{};
        const bool created = mapped && CreateProcessW(gdb, args.data(), nullptr, nullptr, TRUE,
            EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, directory.c_str(),
            &info.StartupInfo, &child);
        DeleteProcThreadAttributeList(info.lpAttributeList);
        if (!created) return fail("Cannot start GDB");
        process_.value = child.hProcess;
        Handle thread{child.hThread};
        if (!AssignProcessToJobObject(job_.value, child.hProcess) || ResumeThread(child.hThread) == DWORD(-1)) {
            TerminateProcess(child.hProcess, 1);
            return fail("Cannot start the isolated debugger");
        }
        return {};
    }
    void terminate() {
        if (!job_.value) return;
        TerminateJobObject(job_.value, 1);
        const auto limit = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info{};
        while (QueryInformationJobObject(job_.value, JobObjectBasicAccountingInformation, &info, sizeof(info), nullptr)
               && info.ActiveProcesses && std::chrono::steady_clock::now() < limit)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }

  public:
    bool alive() {
        return process_.value && WaitForSingleObject(process_.value, 0) == WAIT_TIMEOUT;
    }
    int read(std::span<char> target, bool game) {
        DWORD available{}, count{};
        if (game || !PeekNamedPipe(out_.value, nullptr, 0, nullptr, &available, nullptr) || !available) return 0;
        return ReadFile(out_.value, target.data(), std::min(available, DWORD(target.size())), &count, nullptr)
            ? int(count) : 0;
    }
    int write(std::string_view message) {
        DWORD count{};
        const auto size = DWORD(std::min<std::size_t>(8192, message.size()));
        if (WriteFile(in_.value, message.data(), size, &count, nullptr)) return int(count);
        return GetLastError() == ERROR_PIPE_BUSY ? 0 : -1;
    }
#elif defined(__unix__) || defined(__APPLE__)
    struct Descriptor {
        int fd{-1};
        ~Descriptor() { if (fd >= 0) ::close(fd); }
    } channel_, game_;
    pid_t child_{-1};

    Status launch(const Path& file, const Path& directory) {
        using Alpha::Engine::fail;
        int sockets[2];
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, sockets)) return fail("Cannot open GDB channel");
        channel_.fd = sockets[0];
        Descriptor remote{sockets[1]};
        if (fcntl(channel_.fd, F_SETFD, FD_CLOEXEC) || fcntl(remote.fd, F_SETFD, FD_CLOEXEC) ||
            fcntl(channel_.fd, F_SETFL, O_NONBLOCK)) return fail("Cannot configure GDB channel");
#ifdef SO_NOSIGPIPE
        int yes = 1;
        if (setsockopt(channel_.fd, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes))) return fail("Cannot configure GDB signals");
#endif
        game_.fd = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
        if (game_.fd < 0 || grantpt(game_.fd) || unlockpt(game_.fd)) return fail("Cannot open game terminal");
        const char* tty = ptsname(game_.fd);
        if (!tty) return fail("Cannot assign game terminal");
        std::string args[]{"gdb", "--quiet", "--nx", "--interpreter=mi2", "-iex", "set auto-load off",
                           "-iex", "set startup-with-shell off", "-iex", "set debuginfod enabled off",
                           "-iex", "set confirm off", "--tty=" + std::string(tty), "--cd=" + directory.string(),
                           "--args", file.string()};
        std::vector<char*> argv;
        for (auto& arg : args) argv.push_back(arg.data());
        argv.push_back(nullptr);
        posix_spawn_file_actions_t actions{};
        if (posix_spawn_file_actions_init(&actions)) return fail("Cannot configure GDB pipes");
        int error{};
        for (int fd : {STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO})
            if (!error) error = posix_spawn_file_actions_adddup2(&actions, remote.fd, fd);
        posix_spawnattr_t attr{};
        if (!posix_spawnattr_init(&attr)) {
            if (!error) error = posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP);
            if (!error) error = posix_spawnattr_setpgroup(&attr, 0);
            pid_t id{};
            if (!error) error = posix_spawnp(&id, argv[0], &actions, &attr, argv.data(), environ);
            if (!error) child_ = id;
            posix_spawnattr_destroy(&attr);
        } else error = EINVAL;
        posix_spawn_file_actions_destroy(&actions);
        if (error) return fail(error == ENOENT ? "Install GDB and add it to PATH" : "Cannot start GDB");
        return {};
    }
    void terminate() {
        const auto game = tcgetpgrp(game_.fd);
        if (game > 1 && game != getpgrp() && game != child_) {
            kill(-game, SIGKILL);
            drainUntil(std::chrono::steady_clock::now() + std::chrono::milliseconds(100));
        }
        if (child_ < 0) return;
        kill(-child_, SIGKILL);
        while (waitpid(child_, nullptr, 0) < 0 && errno == EINTR) {}
        child_ = -1;
    }

  public:
    bool alive() {
        if (child_ < 0) return false;
        const auto result = waitpid(child_, nullptr, WNOHANG);
        if (result == child_ || (result < 0 && errno == ECHILD)) child_ = -1;
        return child_ >= 0;
    }
    int read(std::span<char> target, bool game) {
        const auto n = ::read(game ? game_.fd : channel_.fd, target.data(), target.size());
        return n > 0 ? int(n) : 0;
    }
    int write(std::string_view message) {
#ifdef MSG_NOSIGNAL
        constexpr int flags = MSG_NOSIGNAL;
#else
        constexpr int flags = 0;
#endif
        const auto n = send(channel_.fd, message.data(), message.size(), flags);
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) return 0;
        return int(n);
    }
#else
    Status launch(const Path&, const Path&) { return Alpha::Engine::fail("GDB is unavailable on this host"); }
    void terminate() {}
  public:
    bool alive() { return false; }
    int read(std::span<char>, bool) { return 0; }
    int write(std::string_view) { return -1; }
#endif

  private:
    void drainUntil(std::chrono::steady_clock::time_point limit, std::string_view command = {}) {
        std::array<char, 8192> buffer;
        while (alive() && std::chrono::steady_clock::now() < limit) {
            if (!command.empty()) {
                const int count = write(command);
                if (count < 0) command = {};
                else command.remove_prefix(count);
            }
            bool received = false;
            for (bool output : {false, true})
                for (int i = 0; i < 8 && read(buffer, output) > 0; ++i) received = true;
            if (!received) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
  public:
    DebuggerProcess() = default;
    DebuggerProcess(const DebuggerProcess&) = delete;
    DebuggerProcess& operator=(const DebuggerProcess&) = delete;
    Status start(const Path& file, const Path& directory) { return launch(file, directory); }
    ~DebuggerProcess() {
        drainUntil(std::chrono::steady_clock::now() + std::chrono::milliseconds(300), "-gdb-exit\n");
        terminate();
    }
};
}
