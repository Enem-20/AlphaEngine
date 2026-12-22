#pragma once

#include <Alpha/Engine/Shared.hpp>

namespace Alpha::Engine::detail {

class StaticModules final {
    bool open_{};
    bool lua_{};

public:
    StaticModules() noexcept = default;
    explicit StaticModules(bool lua) noexcept : open_(true), lua_(lua) {}

    [[nodiscard]] Result<bool> hasModule(SharedKey name) const {
        if (!open_) return fail("Device is not open");
        return name == "AlphaRenderer" || name == "AlphaAudio" || (lua_ && name == "AlphaPortableLua");
    }
};

}
