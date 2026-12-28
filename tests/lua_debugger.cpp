#include "Check.hpp"
#include "LuaDebugger.hpp"
#include <Alpha/Engine/PortableLua.hpp>
#include <algorithm>
#include <cstdlib>
#include <thread>

using namespace Alpha::Engine;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

int main() {
    const auto root = fs::current_path() / ("lua-debug-" + std::to_string(Clock::now().time_since_epoch().count()));
    const auto session = root / "session";
    const auto path = root / "src/ui.lua";
    CHECK(fs::create_directories(path.parent_path()));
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
    std::ofstream(path, std::ios::binary) << source;
    Editor::LuaDebugger debug;
    const Editor::LuaDebugger::Breakpoint points[]{{path, 7}};
    MUST(debug.start(root, session, points));
#if defined(_WIN32)
    CHECK(!_putenv_s("ALPHA_LUA_DEBUG", session.string().c_str()));
#else
    CHECK(!setenv("ALPHA_LUA_DEBUG", session.c_str(), 1));
#endif
    alignas(16) unsigned char storage[65536];
    Transform transform{};
    PortableLua vm;
    MUST(vm.open(storage, sizeof(storage), source, sizeof(source) - 1, transform));
    auto wait = [&](int expected) {
        const auto until = Clock::now() + 3s;
        while (!debug.paused() && Clock::now() < until) {
            debug.poll();
            std::this_thread::sleep_for(3ms);
        }
        CHECK(debug.paused() && debug.frames().front().file == path);
        CHECK(!expected || debug.frames().front().line == expected);
    };
    auto local = [&](std::string_view name, std::string_view value) {
        return std::ranges::any_of(debug.locals(), [&](const auto& entry) {
            return entry.name == name && entry.value == value;
        });
    };
    std::jthread run([&] { MUST(vm.update(0.25f)); });
    wait(7);
    CHECK(local("x", "40"));
    debug.stepIn();
    wait(2);
    CHECK(debug.frames().size() == 2 && local("a", "40"));
    debug.selectFrame(1);
    CHECK(debug.selectedFrame() == 1 && local("x", "40"));
    debug.stepOver();
    wait(3);
    CHECK(local("b", "41"));
    debug.stepOut();
    wait(8);
    CHECK(local("y", "42"));
    MUST(debug.breakpoints({}));
    debug.resume();
    run.join();
    CHECK(transform.position.x == 42);
    debug.pause();
    std::jthread next([&](std::stop_token token) {
        while (!token.stop_requested()) {
            MUST(vm.update(0.25f));
            std::this_thread::sleep_for(5ms);
        }
    });
    wait(0);
    CHECK(debug.stopRevision() == 5);
    next.request_stop();
    debug.stop();
    next.join();
    MUST(vm.close());
    constexpr char loop[] = "function Update() while true do end end";
    MUST(vm.open(storage, sizeof(storage), loop, sizeof(loop) - 1, transform));
    auto status = vm.update(0.25f);
    CHECK(!status && status.error().find("instruction limit") != std::string::npos);
    MUST(vm.close());
    CHECK(fs::remove(path));
    CHECK(fs::remove(path.parent_path()));
    CHECK(fs::remove(session));
    CHECK(fs::remove(root));
}
