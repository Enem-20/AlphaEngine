#include "Arena.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/NetworkMonitor.hpp>
#include <Alpha/Engine/SecureDatagram.hpp>
#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif
#if ALPHA_MULTIPLAYER_RENDERER
#include "View.hpp"
#endif
#include <charconv>
#include <chrono>
#include <cstdio>
#include <memory>
#include <thread>

using namespace Alpha::Engine;
using Net::SecureDatagram;
using Net::Endpoint;

namespace {
using Clock = std::chrono::steady_clock;
constexpr auto interval = std::chrono::nanoseconds(1'000'000'000 / 60);

void report(const Net::Metrics& m) {
    std::printf("players=%u tx=%u/%lluB rx=%u/%lluB rejected=%u stale=%u gaps=%u rtt=%.0fms pending=%u "
                "replayed=%u corrections=%u reconnects=%u full=%u delta=%u resync=%u world=%u delayed=%u drops=%u\n",
                m.peers, m.sentPackets,
                static_cast<unsigned long long>(m.sentBytes), m.receivedPackets,
                static_cast<unsigned long long>(m.receivedBytes), m.rejected, m.stale, m.gaps, m.rttMs,
                m.pending, m.replayed, m.corrections, m.reconnects, m.fullUpdates, m.deltaUpdates, m.resyncs,
                m.worldObjects, m.delayed, m.simulatedDrops);
}

Status publish(std::string_view line) {
    if (line.empty() || std::fwrite(line.data(), 1, line.size(), stdout) != line.size() ||
        std::fputc('\n', stdout) == EOF || std::fflush(stdout)) return fail("Network monitor output unavailable");
    return {};
}

Status serve(Runtime& runtime, SecureDatagram& socket, Arena::Game game, unsigned ticks, bool monitor) {
    Arena::Server server;
    Arena::Match match{game};
    auto ticket = [&] { return socket.ticket(); };
    std::unique_ptr<FrameProfiler> profiler;
    if (monitor) {
        profiler = std::make_unique<FrameProfiler>();
        profiler->record(true);
        if (auto s = publish(Net::Monitor::ready); !s) return s;
    }
    auto next = Clock::now();
    for (unsigned i = 0; !ticks || i < ticks; ++i) {
        if (auto s = match.advance(runtime); !s) return s;
        if (profiler) {
            {
                auto frame = profiler->frame(runtime);
                if (auto s = server.tick(runtime, socket, match, ticket); !s) return s;
            }
            if ((i + 1) % 15 == 0 || i + 1 == ticks) {
                char buffer[Net::Monitor::capacity];
                if (auto s = publish(Net::Monitor::write(profiler->network(), buffer)); !s) return s;
            }
        } else {
            if (auto s = server.tick(runtime, socket, match, ticket); !s) return s;
            if ((i + 1) % 300 == 0) report(server.metrics());
        }
        std::this_thread::sleep_until(next += interval);
    }
    if (!profiler) report(server.metrics());
    return {};
}

Status play(Runtime& runtime, SecureDatagram& socket, Endpoint server, Arena::Game game, unsigned ticks, bool manual) {
    auto session = [&] { return unsigned(socket.ticket()) | 1u; };
    Arena::Client client(server, session());
    auto next = Clock::now();
    for (unsigned i = 0; (!ticks || i < ticks) && !runtime.shouldQuit(); ++i) {
        Arena::Game::Input input;
#if ALPHA_MULTIPLAYER_RENDERER
        if (manual) {
            auto window = runtime.windows().main();
            if (window && window->isKeyPressed(Key::Escape)) break;
            if (window && window->isKeyPressed(Key::R))
                if (auto s = client.reconnect(runtime, session()); !s) return s;
            input = Arena::controls(runtime, client.viewTick());
        } else
#endif
        {
            input.movement.x = (i / 60) % 2 ? -127 : 127;
            input.movement.jump = i % 120 == 20;
            input.tag = i % 40 == 12;
            input.view = client.viewTick();
        }
        const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch());
        if (auto s = client.tick(runtime, socket, game, input, unsigned(now.count())); !s) return s;
#if ALPHA_MULTIPLAYER_RENDERER
        if (manual) {
            if (auto s = Arena::draw(runtime, game, client); !s) return s;
        }
#endif
        std::this_thread::sleep_until(next += interval);
    }
    const auto& state = client.predicted();
    std::printf("acknowledged=%u predictedX=%.2f height=%.2f clip=%u time=%.2f tags=%u ",
                client.acknowledged(), state.character.pose.position.x, state.character.pose.position.y,
                state.character.animation.clip, state.character.clock.time, state.score.points);
    report(client.metrics());
    return manual || client.acknowledged() ? Status{} : fail("Server did not acknowledge input");
}

bool number(std::string_view text, unsigned& value) {
    auto end = text.data() + text.size();
    auto parsed = std::from_chars(text.data(), end, value);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

// Local editor sessions use a private stdin pipe, one slot byte and 32
// binary bytes per player. No key in an argument, scene or profile record.
Status readKeys(Net::SceneCredentials& keys, bool client, unsigned& player) {
#if defined(_WIN32)
    if (_setmode(_fileno(stdin), _O_BINARY) == -1) return fail("Cannot open key pipe");
#endif
    unsigned slots{};
    for (int index; (index = std::fgetc(stdin)) != EOF;) {
        if (index < 1 || index > 8 || (slots & (1u << index)) || (client && slots))
            return fail("Invalid key slot in editor session");
        Net::scene_security::Key key;
        const auto bytes = std::fread(key.data(), 1, key.size(), stdin);
        auto result = bytes == key.size() ? keys.set(unsigned(index), key) : Status(fail("Incomplete editor key"));
        Net::scene_security::clear(key);
        if (!result) return result;
        slots |= 1u << index;
        if (client) player = unsigned(index);
    }
    if (!slots || std::ferror(stdin)) return fail("Missing editor keys");
    return {};
}

Status run(int argc, char** argv) {
    const bool monitor = argc > 1 && std::string_view(argv[argc - 1]) == "--profile";
    if (monitor) --argc;
    const bool fromPipe = argc > 1 && std::string_view(argv[argc - 1]) == "--keys-stdin";
    if (fromPipe) --argc;
    const std::string_view mode = argc > 1 ? argv[1] : "server";
    const bool manual = mode == "play";
    if ((!manual && mode != "client" && mode != "server") || (monitor && mode != "server") || argc > 7)
        return fail("Usage: AlphaServer [server|client|play] [ticks] [server IPv4] [lag ms] [jitter ms] [loss %] [--profile]");
    const bool client = mode != "server";
    unsigned ticks = mode == "client" ? 180 : 0;
    if (argc > 2 && !number(argv[2], ticks)) return fail("Invalid tick count");
    auto server = Endpoint::loopback(37550);
    if (argc > 3) {
        std::string_view text(argv[3]);
        server.address = 0;
        for (unsigned i = 0; i < 4; ++i) {
            const auto dot = text.find('.');
            unsigned part{};
            if ((dot == text.npos) != (i == 3) || !number(text.substr(0, dot), part) || part > 255)
                return fail("Invalid IPv4 address");
            server.address = (server.address << 8) | part;
            if (i != 3) text.remove_prefix(dot + 1);
        }
        if (!server.address || (server.address >> 24) >= 224) return fail("Expected a unicast server address");
    }
    Net::Simulation link;
    if ((argc > 4 && (!number(argv[4], link.lagMs) || link.lagMs > 1000)) ||
        (argc > 5 && (!number(argv[5], link.jitterMs) || link.jitterMs > 1000)) ||
        (argc > 6 && (!number(argv[6], link.lossPercent) || link.lossPercent > 100)))
        return fail("Expected lag and jitter up to 1000 ms, loss up to 100 percent");
    SecureDatagram socket;
    {
        unsigned player = 1;
        Net::SceneCredentials keys;
        if (fromPipe) {
            if (auto s = readKeys(keys, client, player); !s) return s;
        } else if (client) {
            const auto* slot = std::getenv("ALPHA_NETWORK_PLAYER");
            if (slot && (!number(slot, player) || !player || player > 8)) return fail("Invalid ALPHA_NETWORK_PLAYER");
        }
        const auto* credentials = fromPipe ? &keys : nullptr;
        auto opened = client ? socket.openClient(server, player, credentials) : socket.openServer(server, credentials);
        if (!opened) return opened;
    }
    auto runtime = Runtime::create({.workers = 1, .windowTitle = "Tag", .width = 960, .height = 540,
                                    .headless = !manual}, argv[0]);
    if (!runtime) return fail(runtime.error());
    runtime->networkSimulation = link;
    if (manual) {
#if ALPHA_MULTIPLAYER_RENDERER
        if (auto s = Arena::openWindow(*runtime, argv[0]); !s) return s;
#else
        return fail("The play mode needs dynamic renderer modules");
#endif
    }
    const Physics::Queries3D world(Arena::level);
    Arena::Game game{{world, Arena::runner::rig}};
    return client ? play(*runtime, socket, server, game, ticks, manual) : serve(*runtime, socket, game, ticks, monitor);
}
}

int main(int argc, char** argv) {
    if (auto s = run(argc, argv); !s) {
        std::fprintf(stderr, "%s\n", s.error().c_str());
        return 1;
    }
}
