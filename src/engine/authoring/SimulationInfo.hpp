#pragma once

#include <Alpha/Engine/Runtime.hpp>
#include <filesystem>
#include <memory>
#include <string_view>

namespace Alpha::Engine::Authoring {
struct SimulationInfo {
    bool available{}, recording{}, replaying{}, seeking{};
    unsigned hz{}, tick{}, total{}, capacity{}, target{};
    unsigned mismatch{}, expected{}, actual{};
    std::string_view reason;
    unsigned seed{1};
    constexpr bool atEnd() const {
        return mismatch || (replaying && tick >= total) || (recording && total == capacity);
    }
};

// The Play module owns the command type. Its lease outlives the opaque recording.
struct SimulationApi {
    using Tape = std::shared_ptr<void>;
    struct Recording {
        Tape tape;
        unsigned ticks{};
        unsigned seed{1};
    };
    SimulationInfo (*inspect)(void*){};
    Tape (*allocate)(){};
    Status (*begin)(void*, void*, unsigned){};
    Status (*advance)(void*, Runtime&, unsigned){};
    void (*end)(void*){};
    Status (*save)(const std::filesystem::path&, std::string_view scene, const void* tape,
                   unsigned ticks, unsigned seed){};
    Result<Recording> (*load)(const std::filesystem::path&, std::string_view scene){};
    void (*seed)(void*, unsigned){};
};
}
