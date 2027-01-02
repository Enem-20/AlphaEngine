#include "Check.hpp"
#include "../src/tools/editor/panels/NetworkLaunch.hpp"
#include <Alpha/Engine/NetworkMonitor.hpp>
#include <Alpha/Engine/SceneSecurity.hpp>
#include <chrono>
#include <thread>

using namespace std::chrono_literals;
namespace Net = Alpha::Engine::Net;

namespace {
using Mode = Editor::NetworkLaunch::Mode;
using Devices = Editor::NetworkLaunch::Devices;

int localGame(int argc, char** argv) {
    CHECK(argc == 13 || argc == 15);
    CHECK(std::string_view(argv[2]) == "0" && std::string_view(argv[3]) == "127.0.0.1");
    for (int i = 4; i <= 6; ++i) CHECK(std::string_view(argv[i]) == "0");
    CHECK(std::string_view(argv[7]) == "--project" && std::string_view(argv[9]) == "--module");
    CHECK(std::string_view(argv[8]) == std::string_view(argv[0]).substr(0, std::string_view(argv[0]).find_last_of("/\\")));
    CHECK(std::string_view(argv[10]) == argv[0] && std::fgetc(stdin) == EOF);
    CHECK(std::string_view(argv[argc - 2]) == "--devices");
    auto devices = std::string_view(argv[argc - 1]);
    if (argc == 13) {
        CHECK(devices == "keyboard-pad");
        return 0;
    }
    CHECK(std::string_view(argv[11]) == "--scene");
    auto scene = std::string_view(argv[12]);
    if (scene == "Old module") {
        std::puts("Incompatible game module");
        return 5;
    }
    CHECK((devices == "pads" && scene == "Two pads") || (devices == "split" && scene == "Split keys"));
    return 0;
}

// Same executable, no graphics or port reservation. The server deliberately
// exceeds the diagnostic buffer before sending its first complete sample.
int child(int argc, char** argv) {
    const std::string_view mode(argv[1]);
    if (mode == "local") return localGame(argc, argv);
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
    const bool secure = argc == 3 && std::string_view(argv[1]) == "--secure";
    const bool project = argc == 6 && std::string_view(argv[1]) == "--project";
    if (!secure && !project && argc > 1) return child(argc, argv);
    const auto exe = std::filesystem::absolute(argv[0]);
    Editor::NetworkLaunch session;
    Editor::NetworkLaunch::State state;
    auto await = [&](auto ready) {
        const auto end = std::chrono::steady_clock::now() + (secure || project ? 20s : 5s);
        do {
            session.poll(state);
            if (ready()) return true;
            std::this_thread::sleep_for(5ms);
        } while (std::chrono::steady_clock::now() < end);
        return false;
    };
    if (secure || project) {
        if (!Net::SceneCredentials::available()) return 77;
        const auto server = std::filesystem::absolute(argv[2]);
        auto exchange = [&](unsigned peers, const char* label) {
            const bool ready = await([&] {
                const auto& m = state.profile.latest();
                return !state.running || (state.profile.active() && m.peers == peers && m.deltaUpdates);
            });
            session.stop(); // Reap the whole group even if a check fails.
            const auto& m = state.profile.latest();
            std::fprintf(stderr, "%s %s, peers=%u full=%u delta=%u\n",
                         label, state.message.c_str(), m.peers, m.fullUpdates, m.deltaUpdates);
            CHECK(ready && state.running && m.sentBytes && m.receivedBytes && m.fullUpdates && !session.started());
        };
        if (secure) {
            session.start(server, 3, true, {.lagMs=10, .jitterMs=6, .lossPercent=5}, true);
            exchange(3, "Sample");
        } else {
            const auto root = std::filesystem::absolute(argv[3]), module = std::filesystem::absolute(argv[4]);
            session.startProject(server, root, module, argv[5], 2, true, {.lagMs=10, .jitterMs=5});
            exchange(2, "Project");
            session.startProject(server, root, module, argv[5], 2, true, {}, Mode::Peer);
            exchange(1, "Peer");
        }
        return 0;
    }
    session.startProject(exe, exe.parent_path(), {}, "Test", 2, false, {});
    session.poll(state);
    CHECK(!state.running && state.message.contains("Build Module"));
    session.startProject(exe, exe.parent_path(), exe, "Test", 3, false, {}, Mode::Peer);
    session.poll(state);
    CHECK(!state.running && state.message.contains("player count"));
    auto local = [&](Devices devices, std::string_view scene) {
        session.startProject(exe, exe.parent_path(), exe, scene, 2, true, {10, 20, 30}, Mode::Local, devices);
        CHECK(await([&] { return !state.running; }) && !state.profile.active());
    };
    local(Devices::KeyboardPad, {});
    CHECK(state.message == "Local game closed");
    local(Devices::Pads, "Two pads");
    CHECK(state.message == "Local game closed");
    local(Devices::Split, "Split keys");
    CHECK(state.message == "Local game closed");
    local(Devices::KeyboardPad, "Old module");
    CHECK(state.message.contains("Build Module"));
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
