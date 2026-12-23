#include "TerminalProcess.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cerrno>
#include <string>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <condition_variable>
#include <mutex>
#include <thread>
#elif defined(__unix__) || defined(__APPLE__)
#include <fcntl.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <util.h>
#else
#include <pty.h>
#endif
#endif

namespace Editor {
using Alpha::Engine::Status;
using Alpha::Engine::fail;

#if defined(_WIN32)
namespace {
struct Handle {
    HANDLE value{};
    Handle() = default;
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { reset(); }
    void reset() {
        if (value) CloseHandle(value);
        value = nullptr;
    }
};
}

struct TerminalProcess::State {
    using Create = HRESULT (WINAPI *)(COORD, HANDLE, HANDLE, DWORD, HANDLE*);
    using Resize = HRESULT (WINAPI *)(HANDLE, COORD);
    using Close = void (WINAPI *)(HANDLE);
    HANDLE console{};
    Resize resize{};
    Close close{};
    Handle input, output, child;
    std::mutex mutex;
    std::condition_variable ready;
    std::string pending;
    bool stopping{};
    std::thread writer;

    void writeLoop() {
        std::unique_lock lock(mutex);
        while (!stopping) {
            ready.wait(lock, [&] { return stopping || !pending.empty(); });
            if (stopping) break;
            auto bytes = pending.substr(0, 4096);
            lock.unlock();
            DWORD count{};
            const auto written = WriteFile(input.value, bytes.data(), DWORD(bytes.size()), &count, nullptr);
            lock.lock();
            if (!written || !count) {
                stopping = true;
                break;
            }
            pending.erase(0, count);
        }
    }
    ~State() {
        {
            std::lock_guard lock(mutex);
            stopping = true;
        }
        ready.notify_one();
        output.reset();
        if (console) close(console);
        if (writer.joinable()) writer.join();
    }
};

Status TerminalProcess::open(const std::filesystem::path& directory, int rows, int columns) {
    close();
    auto next = std::make_unique<State>();
    const auto kernel = GetModuleHandleW(L"kernel32.dll");
    const auto create = reinterpret_cast<State::Create>(GetProcAddress(kernel, "CreatePseudoConsole"));
    next->resize = reinterpret_cast<State::Resize>(GetProcAddress(kernel, "ResizePseudoConsole"));
    next->close = reinterpret_cast<State::Close>(GetProcAddress(kernel, "ClosePseudoConsole"));
    if (!create || !next->resize || !next->close) return fail("This Windows version does not support ConPTY");
    Handle consoleInput, consoleOutput;
    if (!CreatePipe(&consoleInput.value, &next->input.value, nullptr, 0) ||
        !CreatePipe(&next->output.value, &consoleOutput.value, nullptr, 0))
        return fail("Cannot create terminal pipes");
    HANDLE pseudo{};
    if (FAILED(create({SHORT(columns), SHORT(rows)}, consoleInput.value, consoleOutput.value, 0, &pseudo)))
        return fail("Cannot create Windows pseudoconsole");
    next->console = pseudo;
    consoleInput.reset();
    consoleOutput.reset();

    STARTUPINFOEXW info{};
    info.StartupInfo.cb = sizeof(info);
    SIZE_T bytes{};
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    if (!bytes) return fail("Cannot size terminal process attributes");
    auto storage = std::make_unique<std::byte[]>(bytes);
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.get());
    if (!InitializeProcThreadAttributeList(attributes, 1, 0, &bytes))
        return fail("Cannot initialize terminal process attributes");
    info.lpAttributeList = attributes;
    constexpr DWORD_PTR pseudoConsoleAttribute = 0x00020016;
    if (!UpdateProcThreadAttribute(attributes, 0, pseudoConsoleAttribute, pseudo, sizeof(pseudo), nullptr, nullptr)) {
        DeleteProcThreadAttributeList(attributes);
        return fail("Cannot attach the Windows terminal");
    }
    wchar_t system[MAX_PATH]{};
    const auto size = GetSystemDirectoryW(system, MAX_PATH);
    if (!size || size >= MAX_PATH) {
        DeleteProcThreadAttributeList(attributes);
        return fail("Cannot find the Windows command shell");
    }
    const auto shell = std::filesystem::path(system) / L"cmd.exe";
    wchar_t args[] = L"cmd.exe /D";
    PROCESS_INFORMATION process{};
    const auto created = CreateProcessW(shell.c_str(), args, nullptr, nullptr, FALSE,
        EXTENDED_STARTUPINFO_PRESENT, nullptr, directory.c_str(), &info.StartupInfo, &process);
    DeleteProcThreadAttributeList(attributes);
    if (!created) return fail("Cannot start the Windows command shell");
    CloseHandle(process.hThread);
    next->child.value = process.hProcess;
    next->writer = std::thread([session = next.get()] { session->writeLoop(); });
    state_ = std::move(next);
    return {};
}

void TerminalProcess::resize(int rows, int columns) {
    if (state_) state_->resize(state_->console, {SHORT(columns), SHORT(rows)});
}

std::size_t TerminalProcess::read(std::span<char> buffer) {
    if (!state_) return 0;
    DWORD available{}, read{};
    if (PeekNamedPipe(state_->output.value, nullptr, 0, nullptr, &available, nullptr) && available &&
        ReadFile(state_->output.value, buffer.data(), DWORD(std::min<std::size_t>(available, buffer.size())), &read, nullptr))
        return read;
    if (WaitForSingleObject(state_->child.value, 0) == WAIT_OBJECT_0) close();
    return 0;
}

std::size_t TerminalProcess::write(std::string_view input) {
    if (!state_ || input.empty()) return 0;
    std::lock_guard lock(state_->mutex);
    if (state_->stopping) return 0;
    constexpr std::size_t capacity = 64 * 1024;
    const auto count = std::min(input.size(), capacity - state_->pending.size());
    state_->pending.append(input.substr(0, count));
    state_->ready.notify_one();
    return count;
}

#elif defined(__unix__) || defined(__APPLE__)
namespace {
std::string terminalError() {
    return std::system_category().message(errno);
}

winsize terminalSize(int rows, int columns) {
    return {static_cast<unsigned short>(rows), static_cast<unsigned short>(columns), 0, 0};
}
}

struct TerminalProcess::State {
    int master{-1};
    pid_t child{-1};

    ~State() {
        if (master >= 0) ::close(master);
        if (child < 0) return;
        pid_t waited{};
        do { waited = waitpid(child, nullptr, WNOHANG); } while (waited < 0 && errno == EINTR);
        if (!waited) {
            kill(child, SIGKILL);
            while (waitpid(child, nullptr, 0) < 0 && errno == EINTR) {}
        }
    }
};

Status TerminalProcess::open(const std::filesystem::path& directory, int rows, int columns) {
    close();
    std::string shell = "/bin/sh";
    if (const char* configured = SDL_getenv("SHELL"); configured && configured[0] == '/' &&
        access(configured, X_OK) == 0)
        shell = configured;
    std::vector<std::string> environment{"TERM=xterm-256color"};
    if (auto* vars = SDL_GetEnvironmentVariables(SDL_GetEnvironment())) {
        for (auto it = vars; *it; ++it)
            if (!std::string_view(*it).starts_with("TERM="))
                environment.emplace_back(*it);
        SDL_free(vars);
    }
    std::vector<char*> env;
    for (auto& value : environment) env.push_back(value.data());
    env.push_back(nullptr);
    char interactive[] = "-i";
    char* args[]{shell.data(), interactive, nullptr};
    const auto* cwd = directory.c_str();
    auto* program = shell.data();
    auto* envp = env.data();
    auto size = terminalSize(rows, columns);
    auto next = std::make_unique<State>();
    next->child = forkpty(&next->master, nullptr, nullptr, &size);
    if (next->child < 0) return fail("Cannot create terminal: " + terminalError());
    if (!next->child) {
        if (chdir(cwd) == 0) execve(program, args, envp);
        constexpr char error[] = "Cannot start shell in the project directory\r\n";
        (void)::write(STDERR_FILENO, error, sizeof(error) - 1);
        _exit(127);
    }
    if (fcntl(next->master, F_SETFD, FD_CLOEXEC) < 0 ||
        fcntl(next->master, F_SETFL, O_NONBLOCK) < 0)
        return fail("Cannot configure terminal: " + terminalError());
    state_ = std::move(next);
    return {};
}

void TerminalProcess::resize(int rows, int columns) {
    if (!state_) return;
    auto size = terminalSize(rows, columns);
    ioctl(state_->master, TIOCSWINSZ, &size);
}

std::size_t TerminalProcess::read(std::span<char> buffer) {
    if (!state_) return 0;
    const auto count = ::read(state_->master, buffer.data(), buffer.size());
    if (count > 0) return std::size_t(count);
    if (count < 0 && (errno == EINTR || errno == EAGAIN)) return 0;
    close();
    return 0;
}

std::size_t TerminalProcess::write(std::string_view input) {
    if (!state_ || input.empty()) return 0;
    const auto count = ::write(state_->master, input.data(), input.size());
    return count > 0 ? std::size_t(count) : 0;
}

#else
struct TerminalProcess::State {};
Status TerminalProcess::open(const std::filesystem::path&, int, int) { return fail("Integrated terminal unavailable"); }
void TerminalProcess::resize(int, int) {}
std::size_t TerminalProcess::read(std::span<char>) { return 0; }
std::size_t TerminalProcess::write(std::string_view) { return 0; }
#endif

TerminalProcess::TerminalProcess() = default;
TerminalProcess::~TerminalProcess() = default;
void TerminalProcess::close() { state_.reset(); }
bool TerminalProcess::running() const { return bool(state_); }
}
