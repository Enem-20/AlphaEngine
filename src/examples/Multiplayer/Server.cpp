#include <Alpha/Engine/Authority.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <charconv>
#include <chrono>
#include <cmath>
#include <string_view>
#include <cstdio>
#include <thread>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Net;

namespace {
struct Move { static constexpr auto type = "Example.Move.v1"; int x{}, y{}; };
using Host = Authority<Vec3, Move, 8>;
constexpr auto interval = std::chrono::nanoseconds(1'000'000'000 / 60);
constexpr auto spawn = [](Runtime& runtime, unsigned) { return runtime.createObject("Player"); };
constexpr auto valid = [](Move m) { return m.x >= -1 && m.x <= 1 && m.y >= -1 && m.y <= 1; };
void movePlayer(Vec3& p, Move m) {
    p.x += m.x * .1f;
    p.y += m.y * .1f;
}

Status sendMessage(Datagram& socket, Endpoint to, const auto& message) {
    unsigned char bytes[Datagram::mtu];
    auto size = Packet<std::remove_cvref_t<decltype(message)>>::encode(message, bytes);
    if (!size) return fail(size.error());
    return socket.send(to, {bytes, *size});
}

Status serve(Runtime& runtime, Datagram& socket, unsigned ticks) {
    Host host;
    auto next = std::chrono::steady_clock::now();
    for (unsigned i = 0; !ticks || i < ticks; ++i) {
        for (unsigned n = 0; n < 64; ++n) {
            Endpoint from;
            unsigned char data[Datagram::mtu];
            auto length = socket.receive(from, data);
            if (!length) continue;
            if (!*length) break;
            auto message = Packet<Host::Request>::decode({data, *length});
            if (message) (void)host.accept(runtime, from, *message, valid, spawn);
        }
        auto step = [](GameObject& player, Move input) { movePlayer(player.transform().position, input); };
        auto position = [](GameObject& player) { return player.transform().position; };
        auto publish = [&](Endpoint to, const auto& update) { return sendMessage(socket, to, update); };
        if (auto s = host.tick(runtime, 300, step, position, publish); !s)
            std::fprintf(stderr, "%s\n", s.error().c_str());
        std::this_thread::sleep_until(next += interval);
    }
    return {};
}

Status play(Runtime& runtime, Datagram& socket, Endpoint server, unsigned ticks) {
    const auto local = socket.local();
    if (!local) return fail(local.error());
    const unsigned session = local->port;
    Replicas<Vec3, 8> replicas(session);
    Prediction<Vec3, Move> prediction;
    auto next = std::chrono::steady_clock::now();
    unsigned confirmed{}, players{};
    for (unsigned i = 0; !ticks || i < ticks; ++i) {
        (void)prediction.push({(i / 60) % 2 ? -1 : 1, 0}, movePlayer);
        if (auto s = sendMessage(socket, server, prediction.commands(session)); !s) return s;
        for (unsigned n = 0; n < 64; ++n) {
            Endpoint from;
            unsigned char data[Datagram::mtu];
            auto length = socket.receive(from, data);
            if (!length) continue;
            if (!*length) break;
            if (from != server) continue;
            auto frame = Packet<Host::Update>::decode({data, *length});
            if (!frame || !prediction.accepts(frame->ack)) continue;
            auto* mine = frame->find(frame->owner);
            auto validate = [](Vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
            auto project = [](GameObject& player, Vec3 v) { player.transform().position = v; };
            if (!mine || !replicas.apply(runtime, *frame, validate, spawn, project)) continue;
            if (!prediction.reconcile(*mine, frame->ack, movePlayer)) return fail("Invalid acknowledgement");
            replicas.find(runtime, frame->owner)->transform().position = prediction.value();
            confirmed = frame->ack;
            players = frame->count;
        }
        std::this_thread::sleep_until(next += interval);
    }
    std::printf("players=%u acknowledged=%u predictedX=%.2f\n", players, confirmed, prediction.value().x);
    return confirmed ? Status{} : fail("Server did not acknowledge input");
}
bool number(std::string_view text, unsigned& value) {
    auto end = text.data() + text.size();
    auto parsed = std::from_chars(text.data(), end, value);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

Status run(int argc, char** argv) {
    const std::string_view mode = argc > 1 ? argv[1] : "server";
    if ((mode != "client" && mode != "server") || argc > 4)
        return fail("Usage: AlphaServer [server|client] [ticks] [server IPv4]");
    const bool client = mode == "client";
    unsigned ticks = client ? 180 : 0;
    if (argc > 2 && (!number(argv[2], ticks) || (client && !ticks))) return fail("Invalid tick count");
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
    auto runtime = Runtime::create({.workers = 1, .headless = true}, argv[0]);
    if (!runtime) return fail(runtime.error());
    Datagram socket;
    const Endpoint local = (server.address >> 24) == 127 ? Endpoint::loopback(0) : Endpoint{};
    if (auto s = socket.open(client ? local : server); !s) return s;
    return client ? play(*runtime, socket, server, ticks) : serve(*runtime, socket, ticks);
}
}

int main(int argc, char** argv) {
    if (auto s = run(argc, argv); !s) {
        std::fprintf(stderr, "%s\n", s.error().c_str());
        return 1;
    }
}
