#pragma once

#include <Alpha/Contracts/Result.hpp>

#if ALPHA_DOCUMENT_FORMATS
struct Controls {
    static constexpr auto settingsKey = "controls";
    double sensitivity = 1.0;

    [[nodiscard]] Alpha::Engine::Status validate() const {
        if (sensitivity > 0.0 && sensitivity <= 10.0) return {};
        return Alpha::Engine::fail("sensitivity must be positive and at most 10");
    }
};
#endif
