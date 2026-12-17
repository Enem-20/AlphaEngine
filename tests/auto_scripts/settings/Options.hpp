#pragma once
#include <Alpha/Contracts/Result.hpp>

#if ALPHA_DOCUMENT_FORMATS
namespace game {
struct Movement {
    static constexpr auto settingsKey = "movement";
    struct Axis { int step = 2; bool invert = false; } axis;
    static inline int notifications = 0;
    static inline int offset = 0;

    Alpha::Engine::Status validate() const {
        if (axis.step <= 0) return Alpha::Engine::fail("step must be positive");
        return {};
    }
    void onApply() const noexcept {
        ++notifications;
        offset = axis.invert ? -axis.step : axis.step;
    }
};

struct View {
    static constexpr auto settingsKey = "view";
    int zoom = 1;
};
}
#endif
