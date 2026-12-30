#pragma once

#include <cstdint>

namespace Alpha::Engine::Net {

// One-way impairment at the sending endpoint. All zeroes bypass the simulator.
struct Simulation {
    unsigned lagMs{}, jitterMs{}, lossPercent{};
};

// Packet and simulation counters are cumulative across reconnects. Gaps
// count skipped snapshot ticks, including snapshots delivered too late.
struct Metrics {
    std::uint64_t sentBytes{}, receivedBytes{};
    unsigned sentPackets{}, receivedPackets{}, rejected{}, stale{}, gaps{};
    unsigned replayed{}, corrections{}, reconnects{};
    unsigned peers{}, pending{};
    float rttMs{};
    unsigned rttSamples{}; // Accepted echoes in this connection, including a valid zero-ms RTT.
    unsigned simulatedDrops{}, delayed{}, fullUpdates{}, deltaUpdates{}, resyncs{}, worldObjects{};
    unsigned fragmentsSent{}, fragmentsReceived{}, reliableSent{}, reliableReceived{}, retries{};
};

} // namespace Alpha::Engine::Net
