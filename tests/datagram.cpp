#include "Check.hpp"
#include <Alpha/Engine/Datagram.hpp>
#include <array>
#include <chrono>
#include <thread>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Net;
static_assert(!std::is_copy_constructible_v<Datagram> && std::is_nothrow_move_constructible_v<Datagram>);

Result<unsigned> pollPacket(Datagram& socket, Endpoint& from, std::span<unsigned char> bytes) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    do {
        auto result = socket.receive(from, bytes);
        if (!result || *result) return result;
        std::this_thread::yield();
    } while (std::chrono::steady_clock::now() < deadline);
    CHECK(false);
    return 0u;
}

int main() {
    Datagram a, b, backup;
    Endpoint from{};
    std::array<unsigned char, Datagram::mtu> data{}, received{};
    for (unsigned i = 0; i < data.size(); ++i) data[i] = static_cast<unsigned char>(i ^ 0xa5);
    CHECK_ERROR(a.local());
    CHECK_ERROR(a.send(Endpoint::loopback(10000), data));
    CHECK_ERROR(a.receive(from, received));
    MUST(a.open(Endpoint::loopback(0)));
    MUST(b.open(Endpoint::loopback(0)));
    auto sender = MUST(a.local()), receiver = MUST(b.local());
    CHECK(sender.port && sender == Endpoint::loopback(sender.port));
    CHECK(receiver.port && receiver == Endpoint::loopback(receiver.port) && receiver != sender);
    CHECK_ERROR(a.open(Endpoint::loopback(0)));
    CHECK_ERROR(backup.open(receiver));
    MUST(backup.open(Endpoint::loopback(0)));
    CHECK(!MUST(b.receive(from, received)) && from == Endpoint{});
    CHECK_ERROR(b.receive(from, {}));
    CHECK_ERROR(a.send({}, data));
    CHECK_ERROR(a.send(receiver, {}));
    std::array<unsigned char, Datagram::mtu + 32> large{};
    CHECK_ERROR(a.send(receiver, large));
    MUST(a.send(receiver, data));
    CHECK_ERROR(pollPacket(b, from, std::span(received).first(5)));
    CHECK(from == Endpoint{} && !received[0] && !MUST(b.receive(from, received)));
    // A peer using a different transport can exceed our own send limit.
    auto raw = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in dest{};
    dest.sin_family = AF_INET;
    dest.sin_port = htons(receiver.port);
    dest.sin_addr.s_addr = htonl(receiver.address);
    CHECK(::sendto(raw, reinterpret_cast<const char*>(large.data()), int(large.size()), 0,
                   reinterpret_cast<const sockaddr*>(&dest), sizeof(dest)) == int(large.size()));
#if defined(_WIN32)
    ::closesocket(raw);
#else
    ::close(raw);
#endif
    CHECK_ERROR(pollPacket(b, from, received));
    CHECK(from == Endpoint{} && !received[0] && !MUST(b.receive(from, received)));
    Datagram moved(std::move(a));
    backup = std::move(b);
    CHECK_ERROR(a.local());
    CHECK_ERROR(b.local());
    MUST(moved.send(receiver, data));
    CHECK(MUST(pollPacket(backup, from, received)) == data.size() && from == sender && received == data);
    MUST(backup.send(from, std::span(data).first(1)));
    CHECK(MUST(pollPacket(moved, from, received)) == 1 && from == receiver);
    moved.close();
    moved.close();
    MUST(a.open(sender));
}
