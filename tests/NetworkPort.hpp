#pragma once
#include "Check.hpp"
#include <Alpha/Engine/Datagram.hpp>
#include <array>
#include <cstring>
#include <deque>
#include <vector>

// In-memory datagrams with independently controllable queues. Tests can
// reorder, drop, duplicate and corrupt packets without sleeping.
namespace network_test {
using namespace Alpha::Engine;
using Net::Endpoint;

struct PacketData {
    Endpoint from;
    std::vector<unsigned char> bytes;
};
using Network = std::array<std::deque<PacketData>, 4>;
template<unsigned Mtu = Net::Datagram::mtu>
struct Port {
    static constexpr unsigned mtu = Mtu;
    Network& wire;
    Endpoint local;
    Status send(Endpoint to, std::span<const unsigned char> bytes) {
        CHECK(to.port < wire.size() && bytes.size() <= mtu);
        wire[to.port].push_back({local, {bytes.begin(), bytes.end()}});
        return {};
    }
    Result<unsigned> receive(Endpoint& from, std::span<unsigned char> bytes) {
        auto& inbox = wire[local.port];
        if (inbox.empty()) return 0u;
        const auto& packet = inbox.front();
        const unsigned size = packet.bytes.size();
        CHECK(size <= bytes.size());
        std::memcpy(bytes.data(), packet.bytes.data(), size);
        from = packet.from;
        inbox.pop_front();
        return size;
    }
};
} // namespace network_test
