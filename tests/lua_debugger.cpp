#include "Check.hpp"
#include "LuaDebugger.hpp"
#include <Alpha/Engine/PortableLua.hpp>
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <string>
#include <thread>

using namespace Alpha::Engine;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

int main() {
    const auto root = fs::current_path() / ("lua-debug-" + std::to_string(Clock::now().time_since_epoch().count()));
    const auto session = root / "session";
    const auto path = root / "src/ui.lua";
    const auto duplicate = root / "src/scripts/lua/ui.lua";
    const auto standalone = root / "src/standalone.lua";
    CHECK(fs::create_directories(path.parent_path()));
    CHECK(fs::create_directories(duplicate.parent_path()));
    CHECK(fs::create_directory(session));
    constexpr char source[] =
        "local function add(a)\n"
        "  local b = a + 1\n"
        "  return b + 1\n"
        "end\n"
        "function Update(dt)\n"
        "  local x = 40\n"
        "  local y = add(x)\n"
        "  self.setPosition(y, 0, 0)\n"
        "end\n";
    Alpha::IO::OutputFile(path, Alpha::IO::binary) << source;
    CHECK(Editor::LuaSources::scan(root, {}, {}).resolve(Alpha::LuaDebug::key(source)) == path);
    Alpha::IO::OutputFile(duplicate, Alpha::IO::binary) << source;
    CHECK(Editor::LuaSources::scan(root, {}, {}).resolve(Alpha::LuaDebug::key(source)).empty());
    const std::string uniqueSource = std::string(source) + '\n';
    Alpha::IO::OutputFile(standalone, Alpha::IO::binary) << uniqueSource;
    Editor::LuaDebugger debug;
    Editor::DebugBreakpoint points[]{{path, 7}, {standalone, 7}};
    MUST(debug.begin(root, session, points));
    debug.stop();
    CHECK(!debug.active() && !debug.ready() && fs::is_empty(session));
    CHECK_ERROR(debug.finish());
    MUST(debug.begin(root, session, points));
    points[0] = {duplicate, 3};
    const auto deadline = Clock::now() + 3s;
    while (!debug.ready() && Clock::now() < deadline) std::this_thread::sleep_for(1ms);
    CHECK(debug.ready() && fs::is_empty(session));
    MUST(debug.finish());
    CHECK(Alpha::LuaDebug::live(session));
    CHECK(fs::file_size(session / "points") > 0);
    const auto originalTime = fs::last_write_time(session / "points");
#if defined(_WIN32)
    CHECK(!_putenv_s("ALPHA_LUA_DEBUG", session.string().c_str()));
#else
    CHECK(!setenv("ALPHA_LUA_DEBUG", session.c_str(), 1));
#endif
    alignas(16) unsigned char storage[65536];
    Transform transform{};
    PortableLua vm;
    MUST(vm.open(storage, sizeof(storage), source, sizeof(source) - 1, transform, nullptr, nullptr, nullptr,
                 {"src\\scripts\\lua\\", "ui.lua"}));
    std::atomic<bool> done{};
    std::jthread other([&] {
        MUST(vm.update(0.25f));
        done = true;
    });
    const auto until = Clock::now() + 3s;
    while (!done && !debug.paused() && Clock::now() < until) {
        debug.poll();
        std::this_thread::sleep_for(1ms);
    }
    CHECK(done && !debug.paused());
    other.join();
    MUST(vm.close());
    auto wait = [&](int expected, const fs::path& file) {
        const auto until = Clock::now() + 3s;
        while (!debug.paused() && Clock::now() < until) {
            debug.poll();
            std::this_thread::sleep_for(3ms);
        }
        CHECK(debug.paused() && debug.frames().front().file == file);
        CHECK(!expected || debug.frames().front().line == expected);
        CHECK(!fs::exists(session / "command"));
    };
    auto local = [&](std::string_view name, std::string_view value) {
        return std::ranges::any_of(debug.locals(), [&](const auto& entry) {
            return entry.name == name && entry.value == value;
        });
    };
    // A portable chunk without a path is identified by its source bytes.
    MUST(vm.open(storage, sizeof(storage), uniqueSource.data(), unsigned(uniqueSource.size()), transform));
    std::jthread unnamed([&] { MUST(vm.update(0.25f)); });
    wait(7, standalone);
    CHECK(local("x", "40"));
    debug.resume();
    unnamed.join();
    MUST(vm.close());

    transform = {};
    MUST(vm.open(storage, sizeof(storage), source, sizeof(source) - 1, transform, nullptr, nullptr, nullptr,
                 {"src/", "ui.lua"}));
    std::jthread run([&] { MUST(vm.update(0.25f)); });
    wait(7, path);
    CHECK(local("x", "40"));
    debug.stepIn();
    wait(2, path);
    CHECK(debug.frames().size() == 2 && local("a", "40"));
    debug.selectFrame(1);
    CHECK(debug.selectedFrame() == 1 && local("x", "40"));
    debug.stepOver();
    wait(3, path);
    CHECK(local("b", "41"));
    debug.stepOut();
    wait(8, path);
    CHECK(local("y", "42"));
    MUST(debug.breakpoints(points));
    fs::last_write_time(session / "points", originalTime);
    debug.resume();
    run.join();
    CHECK(transform.position.x == 42);
    MUST(vm.close());
    MUST(vm.open(storage, sizeof(storage), source, sizeof(source) - 1, transform, nullptr, nullptr, nullptr,
                 {"src\\scripts\\lua", "ui.lua"}));
    std::jthread switched([&] { MUST(vm.update(0.25f)); });
    wait(3, duplicate);
    MUST(debug.breakpoints({}));
    fs::last_write_time(session / "points", originalTime);
    debug.resume();
    switched.join();
    debug.pause();
    std::jthread next([&](std::stop_token token) {
        while (!token.stop_requested()) {
            MUST(vm.update(0.25f));
            std::this_thread::sleep_for(5ms);
        }
    });
    wait(0, duplicate);
    CHECK(debug.stopRevision() == 7);
    debug.stepIn();
    wait(0, duplicate);
    CHECK(debug.stopRevision() == 8);
    next.request_stop();
    debug.stop();
    next.join();
    MUST(vm.close());
    constexpr char loop[] = "function Update() while true do end end";
    MUST(vm.open(storage, sizeof(storage), loop, sizeof(loop) - 1, transform));
    auto status = vm.update(0.25f);
    CHECK(!status && status.error().find("instruction limit") != std::string::npos);
    MUST(vm.close());
    CHECK(fs::remove(duplicate));
    CHECK(fs::remove(duplicate.parent_path()));
    CHECK(fs::remove(duplicate.parent_path().parent_path()));
    CHECK(fs::remove(standalone));
    CHECK(fs::remove(path));
    CHECK(fs::remove(path.parent_path()));
    CHECK(fs::remove(session));
    CHECK(fs::remove(root));
}
