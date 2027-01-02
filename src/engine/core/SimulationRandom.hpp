#pragma once

namespace Alpha::Engine::Game {
// One stream per owner. Plain 32-bit arithmetic, no shared state or platform APIs.
class SimulationRandom {
    static_assert(sizeof(unsigned) == 4);
    unsigned state_;

public:
    constexpr explicit SimulationRandom(unsigned seed = 1) noexcept : state_(seed ? seed : 1) {}
    constexpr unsigned state() const noexcept { return state_; }
    constexpr unsigned next() noexcept {
        state_ ^= state_ << 13;
        state_ ^= state_ >> 17;
        return state_ ^= state_ << 5;
    }
    // The generator covers [1, UINT_MAX]. Discard the incomplete last bucket.
    constexpr unsigned below(unsigned count) noexcept {
        if (count < 2) return 0;
        const auto limit = ~0u - (~0u % count);
        unsigned value;
        do value = next(); while (value > limit);
        return (value - 1) % count;
    }
    static constexpr SimulationRandom stream(unsigned seed, unsigned owner) noexcept {
        SimulationRandom random(seed + 0x9e3779b9u * (owner + 1));
        random.next();
        return random;
    }
    constexpr void auditSimulation(auto& digest) const { digest.add(state_); }
};
}
