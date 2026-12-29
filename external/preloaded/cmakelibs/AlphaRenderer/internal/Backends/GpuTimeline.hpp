#pragma once

#include "RenderTypes.hpp"
#include <Alpha/Contracts/GpuProfile.hpp>

namespace Alpha::Engine::Render {

inline GpuPass drawPass(const Quad& draw) noexcept {
    if (draw.overlayWindow) return GpuPass::UI;
    if (draw.world() && (draw.shader ? draw.shader->program->lighting : draw.mesh->irradiance != nullptr))
        return GpuPass::Lighting;
    return GpuPass::Geometry;
}

// Timestamps delimit contiguous groups of draws. A query slot can be reserved
// early for a secondary Vulkan command buffer and ordered at execution time.
class GpuTimeline {
public:
    static constexpr unsigned limit = 64, queries = limit + 2;

private:
    struct Marker { GpuPass pass; unsigned query; };
    std::array<Marker, limit> markers_;
    unsigned count_{}, reserved_{};
    bool overflow_{};

public:
    void reset() noexcept { count_ = reserved_ = 0; overflow_ = false; }
    unsigned end() const noexcept { return reserved_ + 1; }
    unsigned reserve() noexcept {
        if (reserved_ < limit) return ++reserved_;
        overflow_ = true;
        return 0;
    }
    void append(GpuPass pass, unsigned query) noexcept { markers_[count_++] = {pass, query}; }
    unsigned mark(GpuPass pass) noexcept {
        if (count_ && markers_[count_ - 1].pass == pass) return 0;
        const auto query = reserve();
        if (query) append(pass, query);
        return query;
    }
    static constexpr std::uint64_t ticks(std::uint64_t first, std::uint64_t last, unsigned bits) noexcept {
        return (last - first) & (UINT64_MAX >> (64 - bits));
    }
    // Round each boundary relative to frame start, so the parts sum to the
    // total even for fractional timestamp periods and wrapping counters.
    GpuTimings sample(const std::uint64_t* times, unsigned bits, double period) const noexcept {
        const auto ns = [&](unsigned query) { return ticks(times[0], times[query], bits) * period; };
        const auto total = ns(end());
        if (!(total < GpuProfile::unavailable)) return {GpuProfile::unavailable};
        GpuTimings result{std::uint32_t(total)};
        if (overflow_ || count_ != reserved_) return result;
        auto current = GpuPass::Setup;
        std::uint32_t previous{};
        for (unsigned i = 0; i < count_; ++i) {
            const auto [pass, query] = markers_[i];
            const auto boundary = ns(query);
            if (boundary < previous || boundary > total) return {result.total};
            result.ns[static_cast<unsigned>(current)] += std::uint32_t(boundary) - previous;
            previous = std::uint32_t(boundary);
            current = pass;
        }
        result.ns[static_cast<unsigned>(current)] += result.total - previous;
        result.breakdown = true;
        return result;
    }
};

}
