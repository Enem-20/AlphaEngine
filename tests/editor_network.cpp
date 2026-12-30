#include "Check.hpp"
#include "../src/tools/editor/panels/NetworkLaunch.hpp"
#include <Alpha/Engine/NetworkMonitor.hpp>
#include <chrono>
#include <thread>

using namespace std::chrono_literals;
namespace Net = Alpha::Engine::Net;

namespace {
// Same executable, no graphics or port reservation. The server deliberately
// exceeds the diagnostic buffer before sending its first complete sample.
int child(int argc, char** argv) {
    const std::string_view mode(argv[1]);
    if (mode == "server") {
        CHECK(argc == 8 && std::string_view(argv[7]) == "--profile");
        if (std::string_view(argv[4]) == "1") return 5;
        const std::string banner(Net::Monitor::capacity + 7, 'x');
        std::printf("%s\nALPHA_RE", banner.c_str());
        std::fflush(stdout);
        std::this_thread::sleep_for(10ms);
        std::puts("ADY");
        Net::Profile profile;
        profile.sample({.peers=2}, std::chrono::steady_clock::now());
        profile.traffic.add(1, "Velocity", 212, 99);
        char buffer[Net::Monitor::capacity];
        const auto line = Net::Monitor::write(profile, buffer);
        CHECK(!line.empty());
        std::puts(line.data());
        std::puts("ALPHA_NET damaged");
        std::fflush(stdout);
    } else {
        CHECK(argc == 7 && (mode == "client" || mode == "play"));
        if (mode == "play") return 6;
    }
    std::this_thread::sleep_for(12s);
    return 0;
}
}

int main(int argc, char** argv) {
    if (argc > 1) return child(argc, argv);
    const auto exe = std::filesystem::absolute(argv[0]);
    Editor::NetworkLaunch session;
    Editor::NetworkLaunch::State state;
    auto await = [&](auto ready) {
        const auto end = std::chrono::steady_clock::now() + 5s;
        do {
            session.poll(state);
            if (ready()) return true;
            std::this_thread::sleep_for(5ms);
        } while (std::chrono::steady_clock::now() < end);
        return false;
    };
    session.start(exe, 0, true, {});
    session.poll(state);
    CHECK(!state.running && !state.profile.active());
    session.start(exe, 2, true, {});
    CHECK(await([&] { return state.running && state.profile.active(); }));
    CHECK(state.profile.latest().peers == 2 && state.profile.traffic.entries().size() == 1);
    CHECK(state.profile.traffic.entries()[0].sentBytes == 212);
    session.stop();
    CHECK(!session.started());
    session.start(exe, 2, true, {.lagMs=1});
    CHECK(await([&] { return !state.running; }));
    CHECK(state.message.starts_with("Server exited") && !state.profile.active());
    session.start(exe, 1, false, {});
    CHECK(await([&] { return !state.running; }));
    CHECK(state.message.starts_with("Client exited"));
}
