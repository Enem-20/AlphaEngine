#pragma once

#include <Alpha/Engine/Module.hpp>
#include <string>

namespace Audio {
#if ALPHA_DOCUMENT_FORMATS
struct Settings {
    static constexpr auto settingsKey = "audio";
    double volume = 1.0;

    [[nodiscard]] Alpha::Engine::Status validate() const {
        if (volume >= 0.0 && volume <= 1.0) return {};
        return Alpha::Engine::fail("volume must be between 0 and 1");
    }
    void onApply(void* state) const noexcept;
};
#endif

[[nodiscard]] bool play(const Alpha::Engine::NativeContext& context, const std::string& path) noexcept;
}
