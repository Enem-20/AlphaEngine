#pragma once
#include <cfloat>
#include <string_view>

namespace Alpha::Engine::MaterialRules {
using Name = std::string_view;

inline constexpr Name defaultBlend = "alpha";
inline constexpr Name defaultFilter = "linear";

constexpr bool parameterName(Name name) {
    return !name.empty() && !(name.front() >= '0' && name.front() <= '9') &&
           name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789") == Name::npos;
}

constexpr bool relativePath(Name path) {
    if (path.empty()) return true;
    if (path.front() == '/' || path.front() == '\\' || path.contains(':') || path.contains('\0')) return false;
    bool filename = false;
    for (;;) {
        auto end = path.find_first_of("/\\");
        auto part = path.substr(0, end);
        if (part == "..") return false;
        if (!part.empty() && part != ".") filename = true;
        if (end == Name::npos) return filename;
        path.remove_prefix(end + 1);
    }
}

constexpr bool validChannel(Name key, double value) {
    return key.size() != 1 || !Name("rgba").contains(key.front()) || (value >= 0 && value <= 1);
}

constexpr bool validUV(float offset, float scale) {
    const double end = double(offset) + scale;
    return end >= -FLT_MAX && end <= FLT_MAX;
}

enum class Feature { Vulkan, OpenGL, Compute, Geometry, Tessellation, Wireframe, Stencil, Unknown };

constexpr Feature feature(Name name) {
    if (name == "vulkan") return Feature::Vulkan;
    if (name == "opengl") return Feature::OpenGL;
    if (name == "compute") return Feature::Compute;
    if (name == "geometry") return Feature::Geometry;
    if (name == "tessellation") return Feature::Tessellation;
    if (name == "wireframe") return Feature::Wireframe;
    if (name == "stencil") return Feature::Stencil;
    return Feature::Unknown;
}

constexpr bool conflictingBackends(const auto& names) {
    bool vulkan = false, opengl = false;
    for (const auto& name : names) {
        vulkan |= name == "vulkan";
        opengl |= name == "opengl";
    }
    return vulkan && opengl;
}
}
