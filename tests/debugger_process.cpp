#include "Check.hpp"
#include "DebuggerReaper.hpp"
#include <fstream>

using namespace std::chrono_literals;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using Process = Editor::DebuggerProcess;

static int debugger(const fs::path& file) {
#if defined(_WIN32)
    const auto pid = GetCurrentProcessId();
#else
    const auto pid = getpid();
#endif
    std::printf("%lu\n", static_cast<unsigned long>(pid));
    std::fflush(stdout);
    if (file.filename() == "blocked") {
        std::this_thread::sleep_for(5s);
        return 1;
    }
    std::array<char, 8192> output{};
    for (int i = 0; i < 128; ++i) std::fwrite(output.data(), 1, output.size(), stdout);
    std::fflush(stdout);
    char input[32]{};
    if (!std::fgets(input, sizeof(input), stdin) || std::string_view(input) != "-gdb-exit\n") return 2;
    std::this_thread::sleep_for(40ms);
    if (!fs::exists(file.parent_path() / "owner")) return 3;
    std::ofstream(file.parent_path().parent_path() / "graceful") << pid;
    return 0;
}

static unsigned long ready(Process& process) {
    std::array<char, 128> bytes{};
    std::string output;
    const auto until = Clock::now() + 3s;
    while (Clock::now() < until && process.alive()) {
        auto n = process.read(bytes, false);
        if (n > 0) {
            output.append(bytes.data(), n);
            if (output.contains('\n')) return std::strtoul(output.c_str(), nullptr, 10);
        }
        std::this_thread::sleep_for(2ms);
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string_view(argv[1]) == "--quiet") return debugger(argv[argc - 1]);
    const auto directory = fs::current_path() / ("debug-process-" + std::to_string(Clock::now().time_since_epoch().count()));
    CHECK(fs::create_directory(directory));
    const auto executable = fs::absolute(argv[0]);
#if defined(_WIN32)
    CHECK(fs::copy_file(executable, directory / "gdb.exe"));
    const auto path = directory.wstring() + L";" + executable.parent_path().wstring() + L";" + _wgetenv(L"PATH");
    CHECK(!_wputenv_s(L"PATH", path.c_str()));
#else
    fs::create_symlink(executable, directory / "gdb");
    CHECK(!setenv("PATH", directory.c_str(), 1));
#endif
    const auto first = directory / "first", second = directory / "second";
    auto start = [&](const fs::path& folder, const char* name) {
        CHECK(fs::create_directory(folder));
        std::ofstream(folder / "owner") << "active";
        auto process = std::make_unique<Process>();
        MUST(process->start(folder / name, folder));
        return process;
    };
    auto blocked = start(first, "blocked");
    auto draining = start(second, "draining");
    const auto a = ready(*blocked), b = ready(*draining);
    CHECK(a > 1 && b > 1 && a != b);
#if defined(_WIN32)
    HANDLE children[]{OpenProcess(SYNCHRONIZE, FALSE, a), OpenProcess(SYNCHRONIZE, FALSE, b)};
    CHECK(children[0] && children[1]);
#endif
    std::string request(8192, 'x');
    bool saturated = false;
    for (int i = 0; i < 1024; ++i) {
        const int count = blocked->write(request);
        CHECK(count >= 0);
        if (!count) {
            saturated = true;
            break;
        }
    }
    CHECK(saturated);
    Editor::DebuggerReaper reaper;
    const auto before = Clock::now();
    reaper.submit(std::move(blocked), first);
    reaper.submit(std::move(draining));
    reaper.submit({}, second);
    CHECK(Clock::now() - before < 250ms);
    CHECK(reaper.busy() && fs::exists(first) && fs::exists(second));
    reaper.wait();
    CHECK(!reaper.busy() && Clock::now() - before < 3s);
    CHECK(!fs::exists(first) && !fs::exists(second));
    unsigned long completed{};
    std::ifstream(directory / "graceful") >> completed;
    CHECK(completed == b);
#if defined(_WIN32)
    CHECK(WaitForMultipleObjects(2, children, TRUE, 0) == WAIT_OBJECT_0);
    for (auto handle : children) CloseHandle(handle);
#else
    for (auto pid : {a, b}) CHECK(waitpid(pid, nullptr, WNOHANG) == -1 && errno == ECHILD);
#endif
    unsigned long last{};
    {
        Editor::DebuggerReaper final;
        auto process = start(first, "draining");
        last = ready(*process);
        CHECK(last > 1);
        CHECK(fs::create_directory(second));
        final.submit(std::move(process));
        final.submit({}, first);
        final.submit({}, second);
    }
    CHECK(!fs::exists(first) && !fs::exists(second));
    std::ifstream(directory / "graceful") >> completed;
    CHECK(completed == last);
    fs::remove_all(directory);
}
