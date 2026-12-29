#pragma once
#include "Surface.hpp"
#include "WorldSamples.hpp"
#include <chrono>
#include <memory>

namespace Editor {
class WorldPanel {
    using Clock = std::chrono::steady_clock;
    std::unique_ptr<WorldSamples> frame_;
    Clock::time_point next_{};
    std::uint64_t selected_{};
    enum View { Cost, Lod, Colliders, Regions } mode_{Cost};
    int offset_{};
    bool requested_{}, running_{};
    float scale_{}, cx_{}, cy_{};
    void map(Surface& ui, Box area, Box info);
    void table(Surface& ui, Box area, Box info);
public:
    void clear() {
        frame_.reset();
        next_ = {};
        selected_ = offset_ = 0;
        scale_ = 0;
    }
    void draw(Surface& ui, Box box, bool recording);
    auto tick(Surface& ui, Alpha::Engine::Runtime& runtime, bool running, bool advancing, auto&& run) {
        if (!running_ && running) clear();
        running_ = running;
        if (!std::exchange(requested_, false) || !running || !advancing) return run();
        const auto now = Clock::now();
        if (now < next_) return run();
        next_ = now + std::chrono::milliseconds(125);
        if (!frame_) frame_ = std::make_unique<WorldSamples>();
        const bool oldPlane = frame_->flat;
        auto status = [&] {
            auto attach = frame_->attach(runtime.draw());
            return run();
        }();
        if (status) {
            frame_->finish(runtime, [&](auto id) { return ui.owns(id); });
            if (oldPlane != frame_->flat) scale_ = 0;
        } else clear();
        return status;
    }
};
}
