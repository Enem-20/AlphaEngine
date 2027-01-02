#pragma once

#include "Utf8.hpp"
#include <Alpha/Contracts/Result.hpp>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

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
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace Editor {
inline std::filesystem::path pathFromUtf8(std::string_view name) {
    auto text = name;
    char32_t point{};
    while (!text.empty())
        if (!Utf8::next(text, point)) return {};
    return std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(name.data()), name.size()));
}

// One bounded, non-interactive child per worker request. Binary mode isolates
// stderr from stdout, and reports overflow instead of returning partial data.
class ToolProcess {
    using Args = std::vector<std::string>;
    bool binary_{};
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
    bool launch(const Args& args, std::string_view form) {
        std::wstring line;
        for (const auto& arg : args)
            if (!argument(line, arg)) return false;
        SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        Handle input{CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &security,
                                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
        Handle writer, reader;
        // MSVC tmpfile can require write access to a drive root. Create an
        // exclusive delete-on-close input in the user's temp directory instead.
        if (!form.empty() && form.size() <= 512) {
            // Short inputs (including ephemeral session keys) fit in a
            // private pipe before spawn and never need a temporary file.
            Handle producer;
            DWORD written{};
            if (!CreatePipe(&reader.value, &producer.value, &security, 4096) ||
                !WriteFile(producer.value, form.data(), DWORD(form.size()), &written, nullptr) ||
                written != form.size()) return false;
        } else if (!form.empty()) {
            std::error_code ec;
            auto dir = std::filesystem::temp_directory_path(ec);
            if (ec || form.size() > MAXDWORD) return false;
            auto name = L"AlphaInput-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                        std::to_wstring(GetCurrentThreadId()) + L"-" + std::to_wstring(GetTickCount64());
            reader.value = CreateFileW((dir / name).c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_DELETE, &security,
                                       CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
            DWORD size{};
            if (reader.value == INVALID_HANDLE_VALUE ||
                !WriteFile(reader.value, form.data(), DWORD(form.size()), &size, nullptr) || size != form.size() ||
                !SetFilePointerEx(reader.value, {}, nullptr, FILE_BEGIN))
                return false;
        }
        if (input.value == INVALID_HANDLE_VALUE || !CreatePipe(&pipe_.value, &writer.value, &security, 65536) ||
            !SetHandleInformation(pipe_.value, HANDLE_FLAG_INHERIT, 0))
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
        info.StartupInfo.hStdInput = reader.value ? reader.value : input.value;
        info.StartupInfo.hStdOutput = writer.value;
        info.StartupInfo.hStdError = binary_ ? input.value : writer.value;
        SIZE_T size{};
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        std::vector<std::byte> storage(size);
        info.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if (!InitializeProcThreadAttributeList(info.lpAttributeList, 1, 0, &size)) return false;
        HANDLE handles[]{input.value, writer.value, reader.value};
        PROCESS_INFORMATION child{};
        const bool created =
            UpdateProcThreadAttribute(info.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles,
                                      reader.value ? sizeof(handles) : 2 * sizeof(HANDLE), nullptr, nullptr) &&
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
        if (WaitForSingleObject(process_.value, binary_ ? 1 : 4) == WAIT_TIMEOUT) return {};
        DWORD code{};
        return GetExitCodeProcess(process_.value, &code) ? int(code) : -1;
    }
    void terminate() {
        TerminateJobObject(job_.value, 1);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
        // The job can report zero members while the child is still exiting.
        // Wait for its process handle before reusing resources such as ports.
        WaitForSingleObject(process_.value, 100);
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info{};
        while (
            QueryInformationJobObject(job_.value, JobObjectBasicAccountingInformation, &info, sizeof(info), nullptr) &&
            info.ActiveProcesses && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
#else
    struct Descriptor {
        int fd{-1};
        ~Descriptor() {
            if (fd >= 0) ::close(fd);
        }
    } pipe_;
    pid_t child_{};

    bool launch(Args& args, std::string_view input) {
        struct Form {
            std::FILE* file;
            ~Form() {
                if (file) std::fclose(file);
            }
        } form{nullptr};
        if (!input.empty() && input.size() <= 512) {
            int ends[2];
#if defined(__linux__)
            if (::pipe2(ends, O_CLOEXEC)) return false;
#else
            if (::pipe(ends)) return false;
#endif
            Descriptor reader{ends[0]}, producer{ends[1]};
#if !defined(__linux__)
            if (fcntl(reader.fd, F_SETFD, FD_CLOEXEC) || fcntl(producer.fd, F_SETFD, FD_CLOEXEC)) return false;
#endif
            if (::write(producer.fd, input.data(), input.size()) != ssize_t(input.size())) return false;
            form.file = fdopen(reader.fd, "rb");
            if (!form.file) return false;
            reader.fd = -1;
        } else if (!input.empty()) {
            form.file = std::tmpfile();
            if (!form.file || fcntl(fileno(form.file), F_SETFD, FD_CLOEXEC) ||
                std::fwrite(input.data(), 1, input.size(), form.file) != input.size() ||
                std::fseek(form.file, 0, SEEK_SET)) return false;
        }
        std::vector<char*> argv;
        for (auto& arg : args)
            argv.push_back(arg.data());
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
            !(binary_ ? posix_spawn_file_actions_addopen(&files, STDERR_FILENO, "/dev/null", O_WRONLY, 0)
                      : posix_spawn_file_actions_adddup2(&files, writer.fd, STDERR_FILENO)) &&
            !(form.file ? posix_spawn_file_actions_adddup2(&files, fileno(form.file), STDIN_FILENO)
                        : posix_spawn_file_actions_addopen(&files, STDIN_FILENO, "/dev/null", O_RDONLY, 0)) &&
            !posix_spawnp(&child_, argv.front(), &files, &attributes, argv.data(), environ);
        posix_spawnattr_destroy(&attributes);
        posix_spawn_file_actions_destroy(&files);
        return launched;
    }
    std::size_t read(char* buffer, std::size_t size) const {
        ssize_t n;
        do
            n = ::read(pipe_.fd, buffer, size);
        while (n < 0 && errno == EINTR);
        return n > 0 ? std::size_t(n) : 0;
    }
    std::optional<int> poll() {
        int status{};
        const auto pid = ::waitpid(child_, &status, WNOHANG);
        if (pid == child_) return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        if (pid < 0 && errno != EINTR) return -1;
        pollfd ready{pipe_.fd, POLLIN, 0};
        if (::poll(&ready, 1, 4) > 0 && !(ready.revents & POLLIN))
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return {};
    }
    void terminate() {
        ::kill(-child_, SIGKILL);
        while (::waitpid(child_, nullptr, 0) == -1 && errno == EINTR) {
        }
    }
#endif

  public:
    template<class Sink = std::nullptr_t>
    Alpha::Engine::Status run(Args& args, std::string& output, auto&& stopped, std::string_view tool = "C++26 compiler",
                              bool binary = false, std::size_t limit = 128 * 1024, std::string_view input = {},
                              Sink sink = nullptr) {
        using Alpha::Engine::fail;
        binary_ = binary;
        const auto name = std::string(tool);
        // Spool optional form input before spawn. The worker can't deadlock writing
        // a full pipe to a child which is still waiting for a network connection.
        if (args.empty() || !launch(args, input)) return fail("Cannot start " + name);
        char buffer[8192];
        std::optional<int> code;
        for (;;) {
            if (stopped()) {
                if (!code) terminate();
                return fail(binary ? name + " cancelled" : "C++26 check cancelled");
            }
            if (const auto n = read(buffer, sizeof(buffer))) {
                if constexpr (!std::is_same_v<Sink, std::nullptr_t>) sink(std::string_view(buffer, n));
                if (binary_ && n > limit - output.size()) {
                    if (!code) terminate();
                    return fail(name + " output exceeds size limit");
                }
                output.append(buffer, std::min(n, limit - output.size()));
                if (!code || output.size() < limit) continue;
            }
            if (code) break;
            code = poll();
        }
        if (*code) return fail(name + " exited with code " + std::to_string(*code));
        return {};
    }
};

} // namespace Editor
