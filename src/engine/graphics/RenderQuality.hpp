#pragma once

#include <Alpha/Contracts/Material.hpp>

namespace Alpha::Engine {

// An absent profile preserves the application's own render graph and lighting cost.
struct RenderQuality {
#if ALPHA_PS1
    static constexpr auto type = "Alpha.RenderQuality.v1";
#else
    static constexpr auto type = "Alpha.RenderQuality.v2";
    // Keep the live renderer's versioned lookup separate from the old
    // on-disk shape. A renderer reading v2 expects a larger structure.
    struct Previous {
        static constexpr auto type = "Alpha.RenderQuality.v1";
        bool perPixel{}, bloom{}, ssao{}, toneMap{}, occlusion{}, autoLod{}, batchInstances{};
        unsigned shadowSize{}, cascades{1};
        float exposure{1}, bloomThreshold{1}, bloomStrength{.2f}, aoStrength{1};
        float lodDistance{25};
        int priority{};
        material_storage::Path environment;
    };
    static RenderQuality upgrade(const Previous& old) noexcept {
        return {old.perPixel, old.bloom, old.ssao, old.toneMap, old.occlusion, old.autoLod,
                old.batchInstances, old.shadowSize, old.cascades, old.exposure, old.bloomThreshold,
                old.bloomStrength, old.aoStrength, old.lodDistance, old.priority, old.environment};
    }
#endif
    enum class Preset { Basic, Balanced, High, Ultra };

    bool perPixel{}, bloom{}, ssao{}, toneMap{}, occlusion{}, autoLod{}, batchInstances{};
    unsigned shadowSize{}, cascades{1};
    float exposure{1}, bloomThreshold{1}, bloomStrength{.2f}, aoStrength{1};
    float lodDistance{25};
    int priority{};
    material_storage::Path environment;
#if !ALPHA_PS1
    float aoRadius{.5f}, aoBias{.05f};
    float screenReflections{}, reflectionDistance{24};
    float volumeDensity{}, volumeAnisotropy{.3f}, volumeDistance{60};
    float contrast{1}, saturation{1}, vignette{};

    bool grade() const { return contrast != 1 || saturation != 1 || vignette > 0; }
    bool cameraDepth() const { return ssao || screenReflections > 0; }
#endif

    static RenderQuality preset(Preset level) {
        RenderQuality q{};
        if (level == Preset::Basic) return q;
        q.perPixel = q.toneMap = q.autoLod = q.batchInstances = q.occlusion = true;
        q.shadowSize = 128;
        if (level == Preset::High || level == Preset::Ultra) {
            q.ssao = q.bloom = true;
            q.cascades = level == Preset::Ultra ? 4 : 2;
            q.shadowSize = level == Preset::Ultra ? 512 : 256;
#if !ALPHA_PS1
            if (level == Preset::Ultra) q.screenReflections = .75f;
#endif
        }
        return q;
    }

    bool valid() const noexcept {
        return shadowSize <= 2048 && (!shadowSize || (shadowSize >= 32 && !(shadowSize & (shadowSize - 1)))) &&
            cascades >= 1 && cascades <= 4 && exposure > 0 && exposure <= 64 &&
            bloomThreshold >= 0 && bloomThreshold <= 64 && bloomStrength >= 0 && bloomStrength <= 8 &&
            aoStrength >= 0 && aoStrength <= 4 && lodDistance > 0 && lodDistance <= 1.e6f &&
#if !ALPHA_PS1
            aoRadius >= .001f && aoRadius <= 100 && aoBias >= 0 && aoBias < 1 &&
            screenReflections >= 0 && screenReflections <= 1 && reflectionDistance > 0 && reflectionDistance <= 1.e4f &&
            volumeDensity >= 0 && volumeDensity <= 10 && volumeAnisotropy >= -.9f && volumeAnisotropy <= .9f &&
            volumeDistance > 0 && volumeDistance <= 1.e4f && contrast >= 0 && contrast <= 4 &&
            saturation >= 0 && saturation <= 4 && vignette >= 0 && vignette <= 1 &&
#endif
            material_storage::valid(environment);
    }
#if ALPHA_PS1
    bool advanced() const { return perPixel || shadowSize || !environment.empty(); }
    bool hdr() const { return toneMap || bloom; }
#else
    bool advanced() const {
        return perPixel || shadowSize || !environment.empty() || volumeDensity > 0 || screenReflections > 0;
    }
    bool hdr() const { return toneMap || bloom || screenReflections > 0; }
#endif
    bool operator==(const RenderQuality&) const = default;
};

}
