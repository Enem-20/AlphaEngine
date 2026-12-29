#pragma once

#include <Alpha/Engine/Runtime.hpp>
#include <memory>
#include <string_view>

namespace Alpha::Engine::Authoring {
struct SimulationInfo {
    bool available{}, recording{}, replaying{}, seeking{};
    unsigned hz{}, tick{}, total{}, capacity{}, target{};
    unsigned mismatch{}, expected{}, actual{};
    std::string_view reason;
    constexpr bool atEnd() const {
        return mismatch || (replaying && tick >= total) || (recording && total == capacity);
    }
};

// The Play module owns the command type. Its lease outlives the opaque recording.
struct SimulationApi {
    using Tape = std::shared_ptr<void>;
    SimulationInfo (*inspect)(void*){};
    Tape (*allocate)(){};
    Status (*begin)(void*, void*, unsigned){};
    Status (*advance)(void*, Runtime&, unsigned){};
    void (*end)(void*){};
};
}
