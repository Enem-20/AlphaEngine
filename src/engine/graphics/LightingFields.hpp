#pragma once

#include <Alpha/Engine/Lighting3D.hpp>

namespace Alpha::Engine {

inline void lightFields(Light3D& value, auto&& field) {
    field("kind",value.kind);
    field("color",value.color);
    field("intensity",value.intensity);
    field("range",value.range);
    field("innerAngle",value.innerAngle);
    field("outerAngle",value.outerAngle);
    field("shadows",value.shadows);
    field("baked",value.baked);
}

inline void lightFields(Surface3D& value, auto&& field) {
    field("metallic",value.metallic);
    field("roughness",value.roughness);
    field("reflection",value.reflection);
    field("emissive",value.emissive);
    field("castShadows",value.castShadows);
    field("receiveShadows",value.receiveShadows);
#if ALPHA_PS1
    // Accept the desktop setting in a shared scene without changing the fixed save schema.
    unsigned char ignoredCutoff{};
    field("alphaCutoff",ignoredCutoff);
#else
    field("alphaCutoff",value.alphaCutoff);
#endif
    field("bakePX",value.bakePX);
    field("bakeNX",value.bakeNX);
    field("bakePY",value.bakePY);
    field("bakeNY",value.bakeNY);
    field("bakePZ",value.bakePZ);
    field("bakeNZ",value.bakeNZ);
    field("baked",value.baked);
}

inline void lightFields(ReflectionProbe3D& value, auto&& field) {
    field("sky",value.sky);
    field("ground",value.ground);
    field("range",value.range);
    field("intensity",value.intensity);
}

}
