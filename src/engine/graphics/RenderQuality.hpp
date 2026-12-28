#pragma once

#include <Alpha/Contracts/Material.hpp>

namespace Alpha::Engine {

// An absent profile preserves the application's own render graph and lighting cost.
struct RenderQuality {
    static constexpr auto type = "Alpha.RenderQuality.v1";
    enum class Preset { Basic, Balanced, High, Ultra };

    bool perPixel{}, bloom{}, ssao{}, toneMap{}, occlusion{}, autoLod{}, batchInstances{};
    unsigned shadowSize{}, cascades{1};
    float exposure{1}, bloomThreshold{1}, bloomStrength{.2f}, aoStrength{1};
    float lodDistance{25};
    int priority{};
    material_storage::Path environment;

    static RenderQuality preset(Preset level) {
        RenderQuality q{};
        if (level == Preset::Basic) return q;
        q.perPixel = q.toneMap = q.autoLod = q.batchInstances = q.occlusion = true;
        q.shadowSize = 128;
        if (level == Preset::High || level == Preset::Ultra) {
            q.ssao = q.bloom = true;
            q.cascades = level == Preset::Ultra ? 4 : 2;
            q.shadowSize = level == Preset::Ultra ? 512 : 256;
        }
        return q;
    }

    bool valid() const noexcept {
        return shadowSize <= 2048 && (!shadowSize || (shadowSize >= 32 && !(shadowSize & (shadowSize - 1)))) &&
            cascades >= 1 && cascades <= 4 && exposure > 0 && exposure <= 64 &&
            bloomThreshold >= 0 && bloomThreshold <= 64 && bloomStrength >= 0 && bloomStrength <= 8 &&
            aoStrength >= 0 && aoStrength <= 4 && lodDistance > 0 && lodDistance <= 1.e6f &&
            material_storage::valid(environment);
    }
    bool advanced() const { return perPixel || shadowSize || !environment.empty(); }
    bool hdr() const { return toneMap || bloom; }
    bool operator==(const RenderQuality&) const = default;
};

}
