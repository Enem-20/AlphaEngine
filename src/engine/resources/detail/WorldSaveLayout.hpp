#pragma once

#include <Alpha/Engine/detail/WorldState.hpp>

namespace Alpha::Engine::detail {
// The high bit of the slot count is unused in v1. New saves carry a scene
// identity and the ordered source IDs, so slot order need not be permanent.
struct WorldSaveLayout {
    static constexpr unsigned indexed = 1u << 31;
    unsigned signature{}, count{}, scene{}, map{}, placed{};
    bool tagged{};

    static unsigned source(const auto& level, unsigned slot) {
        return level.sourceIds ? level.sourceIds[slot] : slot;
    }
    static unsigned identity(const auto& level, const auto* world) {
        auto key = fixed_detail::mix(fixed_detail::hash(level.name), world ? worldKey(*world) : 0);
        for (unsigned i = 0; i < level.count; ++i)
            key = fixed_detail::mix(key, source(level, i));
        return key;
    }
    static Status write(FixedWriter& out, const auto& level, const auto* world, unsigned count) {
        if (count < level.count || count >= indexed) return fail("Invalid world slot count");
        return out.write(identity(level, world), count | indexed, fixed_detail::hash(level.name),
                         world ? worldKey(*world) : 0u, unsigned(level.count));
    }
    Status read(FixedReader& in) {
        if (!in.read(signature, count)) return fail("Missing world header");
        tagged = (count & indexed) != 0;
        count &= ~indexed;
        if (tagged && (!in.read(scene, map, placed) || placed > count))
            return fail("Invalid world header");
        return {};
    }
    bool matches(const auto& level, const auto* world) const {
        if (!level.name) return false;
        if (!tagged) return signature == identity(level, world);
        return scene == fixed_detail::hash(level.name) && placed == level.count &&
               map == (world ? worldKey(*world) : 0u);
    }
    // Fast path for unchanged scenes. A permutation is resolved only on load.
    static unsigned resolve(const auto& level, unsigned position, unsigned id) {
        if (source(level, position) == id) return position;
        for (unsigned i = 0; i < level.count; ++i)
            if (source(level, i) == id) return i;
        return ~0u;
    }
};
}
