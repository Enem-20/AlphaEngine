#pragma once

#include <Alpha/Engine/GameMaterials.hpp>

namespace Alpha::Engine {
inline bool hasPackedAsset(Material*, const char* path) {
    return GameMaterials::contains(path);
}
inline Result<Material> packedAsset(Material*, const char* path) {
    return GameMaterials::describe<Material>(path);
}
}
